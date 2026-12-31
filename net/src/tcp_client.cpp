#include "sg/net/tcp_client.h"

#include "sg/net/asio/asio.h"
#include "error_translation.h"
#include "sg/debug.h"

#include <boost/asio.hpp>
#include <optional>

namespace sg::net {

tcp_client::tcp_client() =default;
tcp_client::tcp_client(std::shared_ptr<io_pool> context)
    : m_context(std::move(context)) {
    /*  Note that a nullptr is effectively same as asking for an internally managed context.
     *
     * connect() needs an asio pool where run() runs reliably (see comments for
     * io_pool::run()). This means that an externally shared pool MUST be guarded */
    if (m_context) {
        if (!m_context->has_guard())
            SG_THROW(std::invalid_argument, "tcp_client requires an io_pool created with a work guard");
        m_context_is_external.store(true);
    }
}

tcp_client::~tcp_client() {
    /* nothing to do, not connected */
    if (!m_session)
        return;

    /*
     * Active disconnection is needed,because reader/writer coroutines hold a shared_ptr<m_session>,
     * so the session won't get disconnected until we request it manually.
     *
     * Three scenarios:
     *
     * - destructor called outside an IO pool thread: just disconnect normally
     * - destructor called inside an IO pool thread
     *   - from internal pool: terminate (an io_pool can't wait for itself to end!)
     *   - from external pool: request async_stop().
     *
     *     We can't do disconnect() for an external pool, as this pool may have only one thread, in
     *     which case it would again deadlock (we wait for the disconnect to go through, but it
     *     won't because the only running thread is blocked).
     *
     */
    if (running_in_io_pool()) {
        if (m_context_is_external)
            m_session->stop_async();
        else {
            sg::debug::write_trace(
                "tcp_client: ~tcp_client() called from one of its own callbacks while using an "
                "internal io_pool");
            std::terminate();
        }
    } else
        disconnect();
}
void tcp_client::connect(const end_point& endpoint, tcp_session::Callbacks callbacks,
                         tcp_session::options_t options, transport_factory make_transport_cb) try {
    /* The user might call connect() from the OnDisconnected callback, but that's a bad idea as it
     * can cause a deadlock */
    if (running_in_io_pool())
        SG_THROW(
            std::logic_error,
            "tcp_client::connect() must not be called from the I/O thread (e.g. from a callback)");

    if (m_session && m_session->is_connected())
        SG_THROW(std::runtime_error, "the client is already connected");

    if (m_session) {
        m_session->stop_async();
        m_session->wait_until_stopped();
        m_session.reset();
    }

    /* If we create an "internal" pool here, it is guardless, so its worker exits once the session
     * is done with it. An external pool is always guarded (enforced by the constructor).
     *
     * We do this because io_pool::run() is only reliable for a pool that was guarded at
     * the start, or for a pool that is fully stopped (see comments for run()).
     *
     * For an internally created pool, we wait for it to stop fully so that run() then always starts
     * a fresh cycle. */
    if (!m_context) {
        m_context = io_pool::create(1, false, nullptr);
    }
    else if (!m_context->has_guard()) {
        if (m_context_is_external)
            SG_THROW(std::logic_error, "an external io_pool MUST always be guarded");

        // pool is internal, in which case wait for it to stop fully
        m_context->wait_for_stop();
    }

    boost::asio::ip::tcp::socket socket(asio_context(*m_context));
    boost::asio::ip::tcp::resolver resolver(asio_context(*m_context));
    const auto endpoints = resolver.resolve(endpoint.ip, std::to_string(endpoint.port));

    /* Keeps a fresh guardless cycle alive until the co_spawn below is queued; without it, the
     * worker would find no work and exit at once. Released as we go out of scope, by which time
     * the session holds a guard of its own. */
    auto work = boost::asio::make_work_guard(asio_context(*m_context));
    m_context->run();

    /* the coroutine must only do the connect itself: tcp_session::start() has a failure path
     * that blocks in wait_until_stopped() until a handler dispatched to the pool runs, so
     * calling it on the pool's (single) worker thread would deadlock. It is run on this thread
     * instead, after fut.get() has freed the worker.
     *
     * The error comes back as a value, and is thrown here: an exception made on the worker and
     * read on this thread is a data race as far as ThreadSanitizer can tell, as it cannot see
     * the (uninstrumented) standard library's reference counting of it. */
    auto fut = boost::asio::co_spawn(
        asio_context(*m_context),
        [&]() -> boost::asio::awaitable<boost::system::error_code> {
            /* cancel_after cancels the connect once the timeout elapses; as_tuple delivers
             * the error code as a value */
            auto result =
                options.connection_timeout_msec
                    ? co_await boost::asio::async_connect(
                          socket, endpoints,
                          boost::asio::cancel_after(
                              std::chrono::milliseconds(options.connection_timeout_msec),
                              boost::asio::as_tuple(boost::asio::use_awaitable)))
                    : co_await boost::asio::async_connect(
                          socket, endpoints, boost::asio::as_tuple(boost::asio::use_awaitable));
            co_return std::get<0>(result);
        },
        boost::asio::use_future);

    if (const auto ec = fut.get(); ec) {
        if (ec == boost::asio::error::timed_out || ec == boost::asio::error::operation_aborted)
            SG_THROW(exceptions::net::time_out);
        SG_THROW(boost::system::system_error, ec);
    }

    m_session = make_tcp_session(asio_context(*m_context), std::move(socket),
                                 std::move(make_transport_cb), std::move(callbacks), options);

    /* Only a negotiated session has a handshake worth waiting on below; the session built the
     * transport, so ask it. */
    const bool negotiated = m_session->is_negotiated();

    try {
        m_session->start();

        /* A negotiated session is only usable once it has handshaked, and start() returns before
         * that. Wait it out, so a peer we could not authenticate is reported from here, where a
         * caller of a blocking connect() is looking for it.
         *
         * Only when there is something to negotiate: doing this unconditionally would turn a
         * plaintext peer that hangs up right after accepting into a throw from connect(). */
        if (negotiated) {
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
} catch (...) {
    /* Whatever failed, the caller gets an sg::exceptions::net error rather than a Boost one */
    std::rethrow_exception(detail::translate_current_exception());
}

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

bool tcp_client::is_connected() const {
    if (m_session)
        return m_session->is_connected();
    return false;
}
void tcp_client::disconnect() {
    if (running_in_io_pool())
        SG_THROW(std::logic_error,
                 "tcp_client::disconnect() must not be called from the I/O thread (e.g. from a callback)");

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
bool tcp_client::running_in_io_pool() const {
    return m_context && m_context->running_in_pool_thread();
}
} // namespace sg::net
