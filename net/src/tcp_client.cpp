#include "sg/net/tcp_client.h"

#include "sg/debug.h"

#include <boost/asio.hpp>

#include <optional>

namespace sg::net {

tcp_client::tcp_client() =default;
tcp_client::tcp_client(std::shared_ptr<asio_io_pool> context)
    : m_context(std::move(context)) {
    /*  Note that a nullptr is effectively same as asking for an internally managed context.
     *
     * connect() needs an asio pool where run() runs reliably (see comments for
     * asio_io_pool::run()). This means that an externally shared pool MUST be guarded */
    if (m_context) {
        if (!m_context->has_guard())
            SG_THROW(std::invalid_argument, "tcp_client requires an asio_io_pool created with a work guard");
        m_context_is_external.store(true);
    }
}

tcp_client::~tcp_client() {
    /* if the asio_io_pool was supplied externally, then it may carry on running after this client
     * is disconnected. This means that the tcp_session won't disconnect, as the reader/writer
     * coroutines will have a shared_ptr to the tcp_session.
     *
     * so ensure that we disconnect if tcp_client is destructed */

    /* to prevent deadlock in cast somehow a callback from the session is calling this destructor,
     * don't wait for session to stop from the session IO thread! */
    if (m_session) {
        if (m_context && m_context->running_in_pool_thread())
            m_session->stop_async();
        else
            disconnect(); // also waits for a connect_async() in progress
    }
}
void tcp_client::connect(const end_point& endpoint, tcp_session::Callbacks callbacks,
                         tcp_session::options_t options, transport_factory make_transport_cb) {
    /* The user might call connect() from the OnDisconnected callback, but that's a bad idea as it
     * can cause a deadlock */
    if (m_context && m_context->running_in_pool_thread())
        SG_THROW(std::logic_error,
                 "tcp_client::connect() must not be called from the I/O thread (e.g. from a callback)");

    auto fut = start_connect(endpoint, std::move(callbacks), options,
                             std::move(make_transport_cb), /*report_failure=*/false);

    try {
        fut.get();

        /* A negotiated session is only usable once it has handshaked, and start() returns before
         * that. Wait it out, so a peer we could not authenticate is reported from here, where a
         * caller of a blocking connect() is looking for it.
         *
         * Only when there is something to negotiate: doing this unconditionally would turn a
         * plaintext peer that hangs up right after accepting into a throw from connect(). */
        if (m_session->is_negotiated()) {
            m_session->wait_until_ready();

            if (!m_session->is_connected()) {
                m_session->wait_until_stopped();
                auto ex = m_session->last_error();
                m_session.reset();

                if (ex)
                    std::rethrow_exception(ex);
                SG_THROW(exceptions::net::other, "the handshake did not complete");
            }
        }
    } catch (...) {
        /* start() has already stopped the session; don't leave a dead session exposed via
         * session() / is_connected() */
        m_session.reset();
        throw;
    }
};

void tcp_client::connect(const end_point& endpoint,
                         tcp_session::Callbacks::OnDataAvailable onReadCb,
                         tcp_session::Callbacks::OnDisconnected onDisconnect,
                         tcp_session::Callbacks::OnPeerFinishedSending onPeerFinishedSending,
                         tcp_session::options_t options, transport_factory make_transport_cb) {
    connect(endpoint,
            tcp_session::Callbacks{.onConnected           = {},
                                   .onDisconnected        = onDisconnect,
                                   .onDataAvailable       = onReadCb,
                                   .onPeerFinishedSending = onPeerFinishedSending},
            options, make_transport_cb);
}

void tcp_client::connect_async(const end_point& endpoint, tcp_session::Callbacks callbacks,
                               tcp_session::options_t options,
                               transport_factory make_transport_cb) {
    m_connecting = start_connect(endpoint, std::move(callbacks), options,
                                 std::move(make_transport_cb), /*report_failure=*/true);
}

std::future<void> tcp_client::start_connect(const end_point& endpoint,
                                            tcp_session::Callbacks callbacks,
                                            tcp_session::options_t options,
                                            transport_factory make_transport_cb,
                                            bool report_failure) {
    const bool inPoolThread = m_context && m_context->running_in_pool_thread();

    if (m_connecting.valid() &&
        m_connecting.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        SG_THROW(std::runtime_error, "the client is already connecting");

    if (m_session) {
        /* is_connected() is false while handshaking, which is still a connection */
        const auto state = m_session->state();
        if (state == tcp_session::state_t::running || state == tcp_session::state_t::handshaking)
            SG_THROW(std::runtime_error, "the client is already connected");

        /* Still stopping: wait for it, except on the I/O thread, where waiting would block the
         * teardown; there the session finishes on its own, as close() holds a shared_ptr to it */
        if (!inPoolThread) {
            m_session->stop_async();
            m_session->wait_until_stopped();
        }
        m_session.reset();
    }

    /* If we create an "internal" pool here, it is guardless, so its worker exits once the session is
     * done with it. An external pool is always guarded (enforced by the constructor).
     *
     * We do this because asio_io_pool::run() is only reliable for a pool that was guarded at
     * the start, or for a pool that is fully stopped (see comments for run()).
     *
     * For an internally created pool, we wait for it to stop fully so that run() then always starts
     * a fresh cycle. Not on its own thread (connect_async() from a callback): the pool is then
     * running, and the handler we are in keeps it running until the work below is queued. */
    if (!m_context) {
        m_context = asio_io_pool::create(1, false, nullptr);
    }
    else if (!m_context->has_guard()) {
        if (m_context_is_external)
            SG_THROW(std::logic_error, "an external asio_io_pool MUST always be guarded");

        if (!inPoolThread)
            m_context->wait_for_stop();
    }

    /* Created before connecting, so that m_session is only ever set here, on the caller's
     * thread. Its work guard keeps a fresh guardless cycle alive until the session is done. */
    auto session = tcp_session::create(m_context->context(),
                                       boost::asio::ip::tcp::socket(m_context->context()),
                                       std::move(make_transport_cb), std::move(callbacks), options);
    m_session = session;

    /* Runs on the session's strand, as the session's own handlers do. start() never blocks on
     * the I/O thread, so this works on a single worker. */
    auto fut = boost::asio::co_spawn(
        session->m_strand,
        [session, endpoint, timeout = std::chrono::milliseconds(options.connection_timeout_msec),
         report_failure]() -> boost::asio::awaitable<void> {
            /* Reports a failure the session will not report itself: it only owes onDisconnected
             * once start() has reached onConnected. */
            const auto report = [&session, report_failure](std::exception_ptr ex) {
                if (report_failure && session->m_callbacks.onDisconnected &&
                    !session->m_disconnection_callback_owed.load(std::memory_order::acquire))
                    session->m_callbacks.onDisconnected.invoke(*session, ex);
            };

            try {
                boost::asio::ip::tcp::resolver resolver(session->m_strand);
                auto [resolveEc, endpoints] = co_await resolver.async_resolve(
                    endpoint.ip, std::to_string(endpoint.port),
                    boost::asio::as_tuple(boost::asio::use_awaitable));
                if (resolveEc)
                    SG_THROW(boost::system::system_error, resolveEc);

                /* cancel_after cancels the connect once the timeout elapses; as_tuple delivers
                 * the error code as a value */
                auto [ec, ignored] =
                    timeout.count()
                        ? co_await boost::asio::async_connect(
                              session->m_socket, endpoints,
                              boost::asio::cancel_after(
                                  timeout, boost::asio::as_tuple(boost::asio::use_awaitable)))
                        : co_await boost::asio::async_connect(
                              session->m_socket, endpoints,
                              boost::asio::as_tuple(boost::asio::use_awaitable));

                if (ec) {
                    if (ec == boost::asio::error::timed_out ||
                        ec == boost::asio::error::operation_aborted)
                        SG_THROW(exceptions::net::time_out);
                    SG_THROW(boost::system::system_error, ec);
                }
            } catch (...) {
                /* never started, so close_impl() will not release its work guard */
                session->m_work_guard.reset();
                report(std::current_exception());
                throw;
            }

            try {
                session->start();
            } catch (...) {
                /* start() has stopped the session, which reports the failure itself if it got as
                 * far as onConnected */
                report(std::current_exception());
                throw;
            }
        },
        boost::asio::use_future);

    /* after queuing the work, so a guardless pool starts its cycle with something to do */
    m_context->run();
    return fut;
}

bool tcp_client::is_connected() const {
    if (m_session)
        return m_session->is_connected();
    return false;
}
void tcp_client::disconnect() {
    if (m_context && m_context->running_in_pool_thread())
        SG_THROW(std::logic_error,
                 "tcp_client::disconnect() must not be called from the I/O thread (e.g. from a callback)");

    /* a connect_async() in progress ends within its connection timeout */
    if (m_connecting.valid())
        m_connecting.wait();

    if (m_session) {
        m_session->stop_async();
        m_session->wait_until_stopped();
    }
}

tcp_session& tcp_client::session() {
    if (!m_session)
        SG_THROW(std::logic_error, "tcp_session not started");

    return *m_session.get();
}
} // namespace sg::net
