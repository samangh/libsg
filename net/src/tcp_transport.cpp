#include "tcp_transport_plain.h"

namespace sg::net {

std::unique_ptr<tcp_transport> make_transport(const transport_factory& factory,
                                              asio_tcp_socket& socket) {
    if (factory)
        return factory(socket);

    return std::make_unique<tcp_transport_plain>(socket);
}

} // namespace sg::net
