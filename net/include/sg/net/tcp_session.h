#pragma once

#include "net.h"
#include "sg/buffer.h"
#include "sg/callback.h"
#include "tcp_native.h"

#include <concepts>
#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>

namespace sg::net {

namespace detail {
class tcp_session_impl;
}

/** @brief One TCP connection.
 *
 * Sessions are made by tcp_server and tcp_client (or by @c make_tcp_session() in
 * sg/net/asio/asio.h), and handed out as @c shared_ptr. */
class SG_NET_EXPORT tcp_session : public std::enable_shared_from_this<tcp_session> {
  public:
    struct options_t {
        /* if set to true, the `on_data_available_cb_t` will be called when there is data available,
         * but the data won't have been read from the socket. You'll have to manually read it from
         * the native handle.
         *
         * This is useful if you want to pass the native handle to another library for reading,
         * etc.*/
        bool dont_read {false};

        keepalive_t keepalive{};
        unsigned timeout_msec{5000}; // 0 = don't timeout

        /* Time out on connection attempt.
         *
         * Each OS has a global maximum connection timeout. The actual time out will be the shorter
         * of `connection_timeout_msec` and the OS global default.
         *
         *   - `tcp_syn_retries` on Linux, which by dfault is ~180 seconds
         *   - `MaxSynRetransmissions` on Windows, which by default is ~21 seconds
         *
         * Note that the connection timeout does not apply to DNS resolving. The DNS resolve timeout
         * is set globally by the system/os.
         */
        unsigned connection_timeout_msec{10000}; // 0 = let OS do connection timeout
        int recv_buffer_size{0};                 // 0 = use default OS value
        int send_buffer_size{0};                 // 0 = use default OS value

        /* Maximum number bytes that may be pending in the write buffer before write() starts
         * refusing data.
         *
         * For TLS connections, this is counted before encryption is applied. */
        size_t write_high_water_mark{0}; // 0 = unlimited

    };

    struct Callbacks {
        CREATE_CALLBACK(OnConnected, void(tcp_session&))
        CREATE_CALLBACK(OnNegotiated, void(tcp_session&))
        CREATE_CALLBACK(OnDisconnected, void(tcp_session&, std::exception_ptr))
        CREATE_CALLBACK(OnDataAvailable, void(tcp_session&, const std::byte*, size_t))
        CREATE_CALLBACK(OnPeerFinishedSending, void(tcp_session&))

        /** Callbacks:
         *
         *  - onNegotiated
         *
         *    Called once the session is fully up and carrying data: after a negotiated transport
         *    finishes its handshake, or immediately for a plain one (whose negotiation is a no-op).
         *    Fires after onConnected and before the first onDataAvailable, with the session in the
         *    `running` state so it accepts write(). Not called if the handshake fails or a stop
         *    races it -- onDisconnected carries the reason in that case.
         *
         *  - onPeerFinishedSending
         *
         *    Setting it opts in to half-close: the session stays `running` even if the peer seends
         *    EOF on read, so write() still works. Session stays connected and it is ended by you
         *    (stop_async(), which drains as usual and reports a clean disconnection) or by a write
         *    failing. Nothing more is read, so a peer that has gone altogether is only noticed when
         *    you write to it. Typically: send the reply, then stop_async().
         *
         *    Only called while the session is `running`. If a stop is already under way when the
         *    peer finishes, it is not called.
         *
         *    Left unset, the peer finishing sending ends the session at once, and onDisconnected
         *    is handed the end-of-file error, as it always was.
         *
         *  - onDisconnected
         *
         *    Handed the reason the session ended, or nullptr if it ended cleanly. A network error
         *    is one of sg::exceptions::net: e.g. connection_closed if the peer finished sending
         *    (and onPeerFinishedSending is not set), time_out, tls_error, or system_error, whose
         *    code() says what the operating system reported. A TLS peer that hangs up without
         *    signing off (no close_notify) gives tls_error, not connection_closed: TLS cannot tell
         *    that from an attacker cutting the stream short. An exception thrown by one of your own
         *    callbacks is handed on as it is. */
        OnConnected onConnected{};
        OnNegotiated onNegotiated{};
        OnDisconnected onDisconnected{};
        OnDataAvailable onDataAvailable{};
        OnPeerFinishedSending onPeerFinishedSending{};
    };

    // For legacy
    typedef Callbacks::OnConnected on_connected_cb_t;
    typedef Callbacks::OnNegotiated on_negotiated_cb_t;
    typedef Callbacks::OnDisconnected on_disconnected_cb_t;
    typedef Callbacks::OnDataAvailable on_data_available_cb_t;

    enum class state_t {running, handshaking, stop_requested, stopping, stopped };

    tcp_session(const tcp_session&) = delete;
    tcp_session& operator=(const tcp_session&) = delete;

    virtual ~tcp_session() = default;

    virtual void start() = 0;

    /** Requests a graceful stop and returns immediately.
     *
     *  Queued writes are drained first, so if a write is in flight this does not complete until
     *  that write finishes or hits @c options_t::timeout_msec. Use @c stop_async_force() if you
     *  would rather drop the pending data than wait. */
    virtual void stop_async() = 0;

    /** As @c stop_async(), but closes the socket at once instead of draining.
     *
     *  Any queued or in-flight write is abandoned, so data already passed to @c write() may not
     *  reach the peer. The disconnection is still reported as clean. Safe to call after
     *  @c stop_async() to escalate a graceful stop that is taking too long. */
    virtual void stop_async_force() = 0;

    virtual void wait_until_stopped() const = 0;

    /** Blocks until the session has settled either way: it is up and usable, or it has stopped.
     *
     *  Must not be called from a callback. */
    virtual void wait_until_ready() const = 0;

    /** returns true only while the session is running and can carry data, and false as soon as a
     * disconnection is requested or in progress.
     *
     * A session whose transport is still negotiating is NOT connected: it has been reported through
     * OnConnected (so callers can find it), but @c write() refuses data until the handshake lands
     * and it reaches @c running. Use @c state() if you need to tell the phases apart. */
    [[nodiscard]] virtual bool is_connected() const noexcept = 0;
    [[nodiscard]] virtual state_t state() const noexcept = 0;

    /** Whether the transport negotiates before it can carry data (TLS does, plain TCP does not).
     *  A negotiated session is not usable -- not @c is_connected() -- until its handshake lands. */
    [[nodiscard]] virtual bool is_negotiated() const noexcept = 0;

    /** @brief The error that stopped the session, or @c nullptr if it stopped cleanly.
     *
     * The same exception OnDisconnected is handed. Useful where there is no callback to read it
     * from -- a blocking caller that wants to know why a TLS handshake was refused, say. */
    [[nodiscard]] virtual std::exception_ptr last_error() const = 0;

    [[nodiscard]] virtual end_point local_endpoint() const = 0;
    [[nodiscard]] virtual end_point remote_endpoint() const = 0;

    virtual void write(sg::shared_c_buffer<std::byte> msg) = 0;
    virtual void write(std::string_view msg) = 0;
    virtual void write(const void* data, size_t size) = 0;

    /** Bytes given to @c write() that the socket has not taken yet: those still queued, plus the
     *  batch currently being written.
     *
     *  Bytes a stopped session never managed to write stay counted, so this is non-zero after a
     *  @c stop_async_force() that dropped data. */
    [[nodiscard]] virtual size_t pending_bytes() const noexcept = 0;

    virtual void set_keepalive(keepalive_t) = 0;
    virtual void set_timeout(unsigned timeoutMSec) = 0;

    /** note: native sockets should ONLY be handled in the I/O thread ((as native handles are not
     *  thread). Use @c run_in_executor to achieve this. */
    [[nodiscard]] virtual native::socket_t native_handle() = 0;

    /** Runs @p func where all the session's I/O operations run, and returns what it returns.
     *
     *  Blocks until @p func has run, and rethrows anything it throws. Runs it at once if called from
     *  there already (e.g. from a session callback). */
    template <typename F>
        requires std::invocable<F&>
    [[nodiscard]] auto run_in_executor(F&& func) {
        using result_t = std::remove_cvref_t<std::invoke_result_t<F&>>;
        if constexpr (std::is_void_v<result_t>) {
            run_in_executor_impl([&] { func(); });
        } else {
            std::optional<result_t> result;
            run_in_executor_impl([&] { result.emplace(func()); });
            return std::move(*result);
        }
    }

    [[nodiscard]] virtual bool running_in_io_thread() const = 0;

  private:
    /* Only the one implementation, so that sg/net/asio/asio.h can rely on it */
    friend class detail::tcp_session_impl;
    tcp_session() = default;

    /* Runs @p func on the session's strand, blocking until it has; rethrows what it throws */
    virtual void run_in_executor_impl(const std::function<void()>& func) = 0;
};

}
