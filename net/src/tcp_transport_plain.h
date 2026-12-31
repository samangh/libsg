#pragma once

#include "sg/net/asio/asio.h"

namespace sg::net {

/** Plain TCP: the socket is the stream, with nothing to negotiate either way and no state. */
class tcp_transport_plain final : public tcp_transport {
  public:
    explicit tcp_transport_plain(asio_tcp_socket& socket) : m_socket(socket) {}

    [[nodiscard]] bool is_negotiated_transport_type() const override { return false; }

    boost::asio::awaitable<void> handshake() override;
    boost::asio::awaitable<void> shutdown() noexcept override;
    boost::asio::awaitable<std::size_t> read_some(boost::asio::mutable_buffer buffer) override;
    boost::asio::awaitable<boost::system::error_code>
    write_all(const std::vector<boost::asio::const_buffer>& buffers, unsigned timeout_msec) override;

  private:
    asio_tcp_socket& m_socket;
};

/** Applies @p factory to @p socket, or gives plain TCP over it if the factory is empty. */
std::unique_ptr<tcp_transport> make_transport(const transport_factory& factory,
                                              asio_tcp_socket& socket);

} // namespace sg::net
