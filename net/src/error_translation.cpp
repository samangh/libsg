#include "error_translation.h"

#include "sg/net/net.h"

#include <boost/asio/error.hpp>
#include <boost/system/system_error.hpp>

#ifdef LIBSG_NET_TLS
    #include <boost/asio/ssl/error.hpp>
#endif

namespace sg::net::detail {

std::exception_ptr make_net_error(const boost::system::error_code& ec) {
    namespace error = boost::asio::error;
    using namespace sg::exceptions::net;

    const auto message = ec.message();

    if (ec == error::timed_out)
        return std::make_exception_ptr(time_out(message));
    if (ec == error::eof)
        return std::make_exception_ptr(connection_closed(message));
    if (ec == error::host_not_found || ec == error::host_not_found_try_again)
        return std::make_exception_ptr(host_not_found(message));
    if (ec == error::network_unreachable)
        return std::make_exception_ptr(network_unreachable(message));

#ifdef LIBSG_NET_TLS
    if (ec.category() == error::get_ssl_category() ||
        ec.category() == boost::asio::ssl::error::get_stream_category())
        return std::make_exception_ptr(tls_error(message));
#endif

    if (ec.category() == boost::system::system_category())
        return std::make_exception_ptr(system_error({ec.value(), std::system_category()}));
    if (ec.category() == boost::system::generic_category())
        return std::make_exception_ptr(system_error({ec.value(), std::generic_category()}));

    return std::make_exception_ptr(other(message));
}

std::exception_ptr translate_current_exception() {
    try {
        throw;
    } catch (const boost::system::system_error& e) {
        return make_net_error(e.code());
    } catch (...) {
        return std::current_exception();
    }
}

} // namespace sg::net::detail
