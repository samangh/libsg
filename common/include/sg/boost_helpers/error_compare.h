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
 * Boost compares two categories by id where it can, and falls back to their addresses where it
 * cannot:
 *
 * @code
 *   // boost/system/detail/error_category.hpp
 *   return rhs.id_ == 0? &lhs == &rhs: lhs.id_ == rhs.id_;
 * @endcode
 *
 * A category only has an id if it was built with one, and Asio's (misc, netdb, addrinfo, ssl,
 * stream) were not, so they are compared by address. Asio is header-only, so each is a
 * function-local static. On Linux every module shares one copy, but on Windows a DLL and the
 * program that loads it each get their own. With libsg built as a DLL, a category reached through
 * an error code made inside sg_net and the same category named in your code then point at two
 * different copies, and `==` says they differ.
 *
 * This compares the category's name instead, which is the same in every copy. Comparing inside the
 * DLL instead would not help, as it fails the other way round for error codes your own code
 * created.
 *
 * @warning Only for a category with no id, where `==` is unreliable. Where a category does have
 *          one, `==` is already right and already safe across modules, so use it: this function
 *          can be *wrong* there, because it falls back to the name whenever `==` says no, and two
 *          distinct categories may share a name. Boost.Beast has two such pairs -- its core
 *          `error_codes` and `error_conditions` are both named "boost.beast", and its websocket
 *          pair both "boost.beast.websocket" -- and this would call each pair equal.
 *
 *          Boost keeps the id private, so this cannot check and refuse; you have to know which
 *          kind you hold. Id-less, as of Boost 1.88: all of Asio's, Beast's zlib and test
 *          categories, all four of Boost.MySQL's, and Boost.MQTT5's. With an id, so not for use
 *          here: @c system_category(), @c generic_category(), and Boost.Beast's core, http and
 *          websocket categories, along with Boost.JSON's, Boost.URL's and Boost.Cobalt's.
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
 * `==` is not enough, and for the categories this must not be used on.
 */
[[nodiscard]] inline bool is_same_error(const boost::system::error_code& lhs,
                                        const boost::system::error_code& rhs) noexcept {
    if (lhs == rhs)
        return true;
    return lhs.value() == rhs.value() && is_same_error_category(lhs.category(), rhs.category());
}

}