#include "error_translation.h"

#include "sg/boost_helpers/error_compare.h"
#include "sg/net/net.h"

#include <boost/asio/error.hpp>
#include <boost/system/system_error.hpp>

#ifdef LIBSG_NET_TLS
    #include <boost/asio/ssl/error.hpp>
#endif

namespace sg::net::detail {

std::exception_ptr make_net_error(const boost::system::error_code& ec) {
    using namespace sg::boost_helpers;
    namespace error = boost::asio::error;

    using namespace sg::exceptions::net;

    const auto message = ec.message();

    /* `ec` may have been made inside another module, so which comparison is right depends on the
     * category: is_same_error()/is_same_error_category() for the ones Asio gave no id to, plain
     * `==` for the ones that have one. See sg/boost_helpers/error_compare.h, which must not be
     * used on the latter. */

    /* timed_out is a basic_error, and those carry boost::system::system_category() */
    if (ec == error::timed_out)
        return std::make_exception_ptr(time_out(message));
    /* eof is a misc_error and host_not_found* are netdb_errors: both categories lack an id */
    if (is_same_error(ec, error::eof))
        return std::make_exception_ptr(connection_closed(message));
    if (is_same_error(ec, error::host_not_found) ||
        is_same_error(ec, error::host_not_found_try_again))
        return std::make_exception_ptr(host_not_found(message));

#ifdef LIBSG_NET_TLS
    if (is_same_error_category(ec.category(), error::get_ssl_category()) ||
        is_same_error_category(ec.category(), boost::asio::ssl::error::get_stream_category()))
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
