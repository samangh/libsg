#pragma once

/** @file
 * @brief Boost.Asio interop for sg::net.
 *
 * The rest of sg::net's headers keep Boost to themselves. This is the one that does not: include
 * it to reach the Asio objects underneath, e.g. to post your own work onto a pool. Doing so makes
 * Boost a dependency of your code.
 */

#include <sg/export/net.h>

#include "asio_io_pool.h"

#include <boost/asio/io_context.hpp>

namespace sg::net {

/** @brief The @c io_context that @p pool runs.
 *
 * Use it to post handlers, create timers, sockets, etc. It is valid for the lifetime of the pool,
 * across run cycles.
 *
 * @warning Do not call @c restart() on the context directly -- the pool derives its lifecycle from
 *          the context's stopped flag, and an external @c restart() would make a finished cycle
 *          appear @c running. Prefer @c asio_io_pool::stop_async() over calling @c stop()
 *          directly. */
[[nodiscard]] SG_NET_EXPORT boost::asio::io_context& asio_context(asio_io_pool& pool);

} // namespace sg::net
