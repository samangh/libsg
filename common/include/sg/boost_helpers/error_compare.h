#pragma once

/** @file
 * @brief Helpers for use with Boost.
 *
 * sg::common's own public headers keep Boost to themselves, and the target links it privately, so
 * this header is the exception: including it makes Boost a dependency of your code, and you need
 * it on your include path yourself. Linking sg::net::asio is one way to get it.
 */

#include <boost/system/error_code.hpp>

#include <cstring>

namespace sg::boost_helpers {

/**
 * @brief True if two error categories are the same category, whichever module created them.
 *
 * Use this instead of `==` to test the category of an error code that may have come from another
 * module, e.g. one that sg_net created:
 *
 * @code
 *   if (sg::boost_helpers::is_same_error_category(ec.category(), boost::asio::error::get_ssl_category()))
 *       { ... }
 * @endcode
 *
 * Boost compares error categories by id, and Asio's categories (misc, netdb, addrinfo, ssl) have
 * none, so for them it compares the categories' addresses instead. Asio is header-only, so each
 * category is a function-local static. On Linux every module shares one copy of it, but on
 * Windows a DLL and the program that loads it each get their own. With libsg built as a DLL, a
 * category reached through an error code made inside sg_net and the same category named in your
 * code then point at two different copies, and `==` says they differ.
 *
 * This compares the category's name instead, which is the same in every copy. Comparing inside the
 * DLL instead would not help, as it fails the other way round for error codes your own code
 * created.
 *
 * @note The name is compared with @c strcmp(): each copy has its own string literal, so the
 *       pointers @c name() returns differ even when the text matches.
 */
[[nodiscard]] inline bool
is_same_error_category(const boost::system::error_category& lhs,
                       const boost::system::error_category& rhs) noexcept {
    if (lhs == rhs)
        return true;
    return std::strcmp(lhs.name(), rhs.name()) == 0;
}

/**
 * @brief True if two error codes are the same error, whichever module created them.
 *
 * Use this instead of `==` to check an error code that may have come from another module, e.g. one
 * that sg_net created:
 *
 * @code
 *   if (sg::boost_helpers::is_same_error(ec, boost::asio::error::eof)) { ... }
 * @endcode
 *
 * Compares the value, and the category as @ref is_same_error_category() does; see there for why
 * `==` is not enough.
 */
[[nodiscard]] inline bool is_same_error(const boost::system::error_code& lhs,
                                        const boost::system::error_code& rhs) noexcept {
    if (lhs == rhs)
        return true;
    return lhs.value() == rhs.value() && is_same_error_category(lhs.category(), rhs.category());
}

}