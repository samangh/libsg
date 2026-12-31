#pragma once

#include <functional>
#include <memory>

namespace sg::net {

/** The byte pipe a tcp_session moves data over. Defined in sg/net/asio/tcp_transport_asio.h,
 *  which you only need to write a transport of your own. */
class tcp_transport;

/** The Boost.Asio socket a transport carries. Defined in sg/net/asio/tcp_transport_asio.h. */
class asio_tcp_socket;

/** Builds transport for a connection, given the socket it will carry.
 *
 * tcp_server makes one session per accepted connection, so it takes one of these rather than
 * transport. The session calls it with its own socket once that socket is in place. Leave it
 * empty for plain TCP; see tls_transport_factory() in sg/net/tls.h for TLS. */
using transport_factory = std::function<std::unique_ptr<tcp_transport>(asio_tcp_socket&)>;

} // namespace sg::net
