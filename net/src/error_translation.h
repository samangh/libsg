#pragma once

#include <boost/system/error_code.hpp>

#include <exception>

namespace sg::net::detail {

/* What sg::net hands out in place of the Boost error @p ec: one of sg::exceptions::net */
[[nodiscard]] std::exception_ptr make_net_error(const boost::system::error_code& ec);

[[noreturn]] inline void throw_net_error(const boost::system::error_code& ec) {
    std::rethrow_exception(make_net_error(ec));
}

/* The exception being handled, with a boost::system::system_error replaced as make_net_error()
 * would. Call from a catch block. */
[[nodiscard]] std::exception_ptr translate_current_exception();

} // namespace sg::net::detail
