#pragma once

#include <boost/system/error_code.hpp>

#include <cstring>

namespace sg::net {

/**
 * @brief True if two error codes are the same error, whichever module created them.
 *
 * Use this instead of `==` to check an error code that came from libsg, e.g. the
 * boost::system::system_error that OnDisconnected is handed:
 *
 * @code
 *   if (sg::net::same_error(e.code(), boost::asio::error::eof)) { ... }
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
