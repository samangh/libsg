#pragma once
#include "asio_io_pool.h"
#include "net.h"
#include "tcp_session.h"

#include <sg/export/net.h>

#include <future>

namespace sg::net {

class SG_NET_EXPORT tcp_client {
  public:
    tcp_client();
    explicit tcp_client(std::shared_ptr<asio_io_pool> context);
    virtual ~tcp_client();

    /** @param make_transport builds the transport once the socket is connected; plain TCP if
     *         unset. See tls_transport_factory() in sg/net/tls.h for a TLS client. */
    void connect(const end_point& endpoint, tcp_session::Callbacks callbacks,
                 tcp_session::options_t options = {}, transport_factory make_transport = {});

    void connect(const end_point& endpoint,
                 tcp_session::Callbacks::OnDataAvailable onReadCb,
                 tcp_session::Callbacks::OnDisconnected onDisconnect,
                 tcp_session::Callbacks::OnPeerFinishedSending onPeerFinishedSending={},
                 tcp_session::options_t options={},
                 transport_factory make_transport={});

    /**
     * Starts connecting and returns at once. Exactly one of these then runs on the I/O thread:
     *  - callbacks.onNegotiated, once the session is usable: connected and, for a negotiated
     *    transport such as TLS, handshaked; or
     *  - callbacks.onDisconnected, with the failure: exceptions::net::time_out if not connected
     *    within options.connection_timeout_msec, or the error, e.g. boost::system::system_error.
     *    If the connect itself failed, the tcp_session passed never started; use it only to
     *    identify the client.
     * After onNegotiated, onDisconnected runs when the connection ends, as with connect().
     *
     * Note that callbacks.onConnected fires on the bare TCP connection, before any handshake, so
     * the session is not yet usable there; onNegotiated is the one to wait on.
     *
     * May be called from the I/O thread. While connecting, is_connected() is false, and
     * disconnect() and the destructor (unless called from the I/O thread) wait for the connect
     * to end, which the connection timeout bounds.
     *
     * @throws std::runtime_error if already connected or connecting.
     */
    void connect_async(const end_point& endpoint, tcp_session::Callbacks callbacks,
                       tcp_session::options_t options = {}, transport_factory make_transport = {});

    [[nodiscard]] bool is_connected() const;
    void disconnect();
    /** @warning the returned reference is invalidated by the next connect(), which destroys the
     *  previous session. Do not hold on to it across one. */
    tcp_session& session();
  private:
    /**
     * Replaces the session with a new one and connects it on its strand, then starts it.
     * The core of both connects; the future is ready once start() has returned, or with the
     * failure. @p report_failure: report a failure the session does not report itself through
     * onDisconnected (connect_async()), rather than only through the future (connect()).
     */
    std::future<void> start_connect(const end_point& endpoint,
                                    tcp_session::Callbacks callbacks,
                                    tcp_session::options_t options,
                                    transport_factory make_transport,
                                    bool report_failure);

    // m_session declared after m_context so that m_session is destructed first
    std::shared_ptr<asio_io_pool> m_context;
    std::shared_ptr<tcp_session> m_session;
    std::atomic<bool> m_context_is_external {false};
    std::future<void> m_connecting; // of the last connect_async(); ready once it has ended
};

}
