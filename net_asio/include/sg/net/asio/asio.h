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

#include <sg/net/asio/error_compare.h>
#include <sg/net/asio/tcp_transport_asio.h>
#include <sg/net/io_pool.h>
#include <sg/net/tcp_session.h>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>

#ifdef LIBSG_NET_TLS
    #include <sg/net/tls.h>
    #include <boost/asio/ssl/context.hpp>
#endif

#include <memory>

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

} // namespace sg::net
