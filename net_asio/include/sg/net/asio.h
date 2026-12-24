#pragma once

/** @file
 * @brief Boost.Asio interop for sg::net.
 *
 * The rest of sg::net's headers keep Boost to themselves. This is the one that does not: include
 * it to reach the Asio objects underneath, e.g. to post your own work onto a pool. Doing so makes
 * Boost a dependency of your code.
 *
 * Link sg::net::asio, not just sg::net, to use it: that target provides this header, and Boost
 * with it.
 */

#include <sg/export/net.h>

#include <sg/net/io_pool.h>
#include <sg/net/tcp_session.h>
#include <sg/net/tcp_transport.h>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/system/error_code.hpp>

#ifdef LIBSG_NET_TLS
    #include <sg/net/tls.h>

    #include <boost/asio/ssl/context.hpp>
#endif

#include <cstddef>
#include <cstring>
#include <memory>
#include <vector>

namespace sg::net {

/** @brief The @c io_context that @p pool runs.
 *
 * Use it to post handlers, create timers, sockets, etc. It is valid for the lifetime of the pool,
 * across run cycles.
 *
 * @warning Do not call @c restart() on the context directly -- the pool derives its lifecycle from
 *          the context's stopped flag, and an external @c restart() would make a finished cycle
 *          appear @c running. Prefer @c io_pool::stop_async() over calling @c stop()
 *          directly. */
[[nodiscard]] SG_NET_EXPORT boost::asio::io_context& asio_context(io_pool& pool);

/** @brief Makes a session over an already connected @p socket. Call @c start() on it to run it.
 *
 * @param context the context @p socket was created on
 * @param factory builds the transport that carries the session's bytes, given the session's own
 *        socket. Empty gives plain TCP; TLS is tls_transport_factory(). The transport is built here
 *        and lives for the session. */
[[nodiscard]] SG_NET_EXPORT std::shared_ptr<tcp_session>
make_tcp_session(boost::asio::io_context& context, boost::asio::ip::tcp::socket socket,
                 transport_factory factory, tcp_session::Callbacks callbacks,
                 tcp_session::options_t options);

/** @brief The executor (a strand) that all of @p session's I/O operations run on. */
[[nodiscard]] SG_NET_EXPORT boost::asio::any_io_executor asio_executor(const tcp_session& session);

#ifdef LIBSG_NET_TLS
/** @brief The Boost.Asio SSL context inside @p context, e.g. to set a verify mode for mutual TLS. */
[[nodiscard]] SG_NET_EXPORT boost::asio::ssl::context& asio_ssl_context(tls_context& context);
#endif

/** @brief The socket of a TCP connection, as handed to a @ref transport_factory.
 *
 * Just a @c boost::asio::ip::tcp::socket, under a name that sg/net/tcp_transport.h can declare
 * without including Boost. */
class asio_tcp_socket : public boost::asio::ip::tcp::socket {
  public:
    explicit asio_tcp_socket(boost::asio::ip::tcp::socket socket)
    : boost::asio::ip::tcp::socket(std::move(socket)) {}
};

/** @brief The byte pipe a tcp_session moves data over.
 *
 * A session owns its lifecycle -- state machine, callbacks, write queue, teardown ordering -- and
 * knows nothing about how the bytes are carried. Implement this to add a transport; the session
 * needs no changes.
 *
 * A transport is bound to one socket for life: the session builds it (through a @ref
 * transport_factory) once the socket is settled into place, and hands it that socket then. The
 * transport holds onto it; nothing is threaded through the calls below.
 *
 * Every operation runs on the session's strand and none overlaps another, except that one read and
 * one write may be in flight at once: sessions are full duplex, and implementations must cope.
 */
class SG_NET_EXPORT tcp_transport {
  public:
    tcp_transport() = default;
    virtual ~tcp_transport() = default;

    /* A transport is bound to its socket for life, so it can be neither copied nor moved. Deleted
     * here, as __declspec(dllexport) would otherwise try to define the implicit ones. */
    tcp_transport(const tcp_transport&) = delete;
    tcp_transport& operator=(const tcp_transport&) = delete;
    tcp_transport(tcp_transport&&) = delete;
    tcp_transport& operator=(tcp_transport&&) = delete;

    /** Whether this transport negotiates with the peer before it can carry data.
     *
     *  A negotiated transport comes up through @ref handshake() and signs off through
     *  @ref shutdown(). Its session stays out of the @c running state, and so refuses writes, until
     *  the handshake lands. */
    [[nodiscard]] virtual bool is_negotiated_transport_type() const = 0;

    /** Negotiates with the peer. */
    virtual boost::asio::awaitable<void> handshake() = 0;

    /** Reads whatever is available. @throws on failure, end of stream included. */
    virtual boost::asio::awaitable<std::size_t> read_some(boost::asio::mutable_buffer buffer) = 0;

    /** Writes every buffer, giving up after @p timeout_msec (0 = wait indefinitely). Returns the
     *  error rather than throwing: what a failure means depends on what the session was doing.
     *
     *  @p buffers is a reference and these are coroutines, so it is not copied into the frame: it
     *  must outlive the @c co_await, and must not be a temporary. */
    virtual boost::asio::awaitable<boost::system::error_code>
    write_all(const std::vector<boost::asio::const_buffer>& buffers, unsigned timeout_msec) = 0;

    /** Tells the peer the stream ended on purpose.
     *
     *  Best effort and never throws: it runs during teardown, which cannot be allowed to fail. */
    virtual boost::asio::awaitable<void> shutdown() noexcept = 0;
};

/**
 * @brief True if two error codes are the same error, whichever module created them.
 *
 * Use this instead of `==` to check an error code that may have come from another module, e.g. one
 * that sg_net created:
 *
 * @code
 *   if (sg::net::is_same_error(ec, boost::asio::error::eof)) { ... }
 * @endcode
 *
 * Boost compares error categories by id, and Asio's categories (misc, netdb, addrinfo, ssl) have
 * none, so for them it compares the categories' addresses instead. Asio is header-only, so each
 * category is a function-local static. On Linux every module shares one copy of it, but on
 * Windows a DLL and the program that loads it each get their own. With libsg built as a DLL, an
 * error code made inside sg_net and `boost::asio::error::eof` made in your code then point at two
 * different copies, and `==` says they differ even though they are the same error.
 *
 * This compares the value and the category's name instead, which are the same in every copy.
 * Comparing inside the DLL instead would not help, as it fails the other way round for error codes
 * your own code created.
 */
[[nodiscard]] inline bool is_same_error(const boost::system::error_code& lhs,
                                     const boost::system::error_code& rhs) noexcept {
    if (lhs == rhs)
        return true;
    return lhs.value() == rhs.value()
        && std::strcmp(lhs.category().name(), rhs.category().name()) == 0;
}

} // namespace sg::net
