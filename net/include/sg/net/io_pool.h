#pragma once
#include <sg/export/net.h>

#include "sg/callback.h"

#include <cstddef>
#include <memory>

namespace sg::net {

namespace detail {
class io_pool_impl;
}

/**
 * @brief A restartable thread pool driving a single Boost.Asio @c io_context.
 *
 * The pool owns a @c boost::asio::io_context and a fixed-size set of worker
 * threads, each of which calls @c io_context::run(). It can be started, stopped
 * and restarted any number of times during its lifetime, and an optional
 * user-supplied callback fires once per stop cycle.
 *
 * The @c io_context itself is only reachable through @c asio_context() in
 * sg/net/asio/asio.h, so that this header does not need Boost.
 *
 * @par Lifecycle
 * Instances pass through three states (see @ref state_t):
 * @c stopped → @c running → @c stopping → @c stopped. A cycle is claimed by
 * @ref run() and ends via @ref stop_async() or — for guardless pools — when
 * the @c io_context runs out of work. The transient @c stopping state indicates
 * that@c io_context has stopped but whose workers and stopped-callback have not
 * yet finished.
 *
 * @par Thread safety
 * All public member functions are safe to call concurrently from multiple
 * threads. @ref run() and @ref stop_async() are mutually serialised via an
 * internal mutex.
 *
 * @par Ownership
 * Instances must be heap-allocated through @ref create(); as this class is
 * intended to be shared across multiple user classes (e.g. tcp_client /
 * tcp_server). Destroying the pool stops it (if running) and waits for it to
 * finish, as @ref stop_async() followed by @ref wait_for_stop() would. As that
 * wait can never finish on one of the pool's own threads, destroying the pool
 * from a worker or from the stopped-callback calls @c std::terminate(). Make
 * sure the last @c shared_ptr to the pool is not released on one of them.
 *
 * @par Calling from a worker thread
 * From a handler running on one of the pool's worker threads:
 * - @ref stop_async() is safe.
 * - @ref run(), @ref restart() and @ref wait_for_stop() throw
 *   @c std::logic_error, as they would otherwise deadlock (or, for @ref run(),
 *   do nothing at best). Note that an exception escaping the handler
 *   terminates the program.
 *
 * @par Stopped callback re-entrancy
 * The @c stopped_cb_t callback runs on a dedicated thread distinct from the
 * pool workers. From inside the callback:
 * - @ref stop_async() is a safe no-op.
 * - @ref wait_for_stop() returns immediately.
 * - @ref run() and @ref restart() throw @c std::logic_error.
 * The callback should not throw; an escaping exception terminates the program.
 *
 * @see boost::asio::io_context
 */
class SG_NET_EXPORT io_pool {
  public:
    /**
     * @brief Lifecycle state of the pool.
     */
    enum class state_t {
        stopped, ///< Idle. No worker threads are running.
        running, ///< Workers are processing the @c io_context.
        stopping ///< Transient: workers are draining toward @c stopped.
    };

    /**
     * @brief Callback invoked once per stop cycle, after all worker threads
     *        have finished and the @c io_context has drained.
     *
     * The pool reference passed in refers to the instance that just stopped.
     * The callback runs on a dedicated thread; see the class-level
     * "Stopped callback re-entrancy" notes for the operations it may perform.
     */
    CREATE_CALLBACK(stopped_cb_t, void(io_pool&))

    io_pool(const io_pool&) = delete;
    io_pool& operator=(const io_pool&) = delete;

    virtual ~io_pool() = default;

    /**
     * @brief Starts the worker threads and begins running the @c io_context.
     *
     * This call does not clear handlers already queued on the @c io_context;
     * any work posted before @c run() is processed once the workers start.
     *
     * If the pool is currently in the @c stopping state, this call blocks until
     * the previous cycle has finished and then begins a new one. The same
     * applies if the pool is nominally @c running but its @c io_context has
     * already stopped (a guardless cycle that drained naturally): the call
     * waits for that cycle to wind down and starts a fresh one, so handlers
     * posted just before calling @c run() are never stranded.
     *
     * @return @c true if a new run cycle was started, @c false if the pool was
     *         already running (and its @c io_context still processing).
     *
     * @throws std::logic_error if called from within the stopped-callback or
     *         from one of the pool's worker threads.
     * @throws std::bad_alloc, or std::system_error if a worker thread cannot
     *         be started; in this case the pool is left in the @c stopped
     *         state.
     *
     * @note Even when @c true is returned, a guardless pool whose
     *       @c io_context has no work may immediately transition out of
     *       @c running before this function returns.
     *
     * @warning This is only reliable on a pool that is guarded or one which was
     *          fully stopped before this call.
     *
     *          This is because ASIO's @c work_finished() has
     *          @c "if(--outstanding_work_==0) stop()", so if @c run() is in-between,
     *          we would assume the ASIO context is running whereas in reality it's just
     *          about to stop.
     */
    virtual bool run() = 0;

    /**
     * @brief Stops the current run cycle and starts a new one.
     *
     * Equivalent to @ref stop_async() + @ref wait_for_stop() + @ref run().
     *
     * @throws std::logic_error if called from within the stopped-callback or
     *         from one of the pool's worker threads; the pool is left untouched.
     */
    virtual void restart() = 0;

    /**
     * @brief Requests the pool to stop and returns immediately.
     *
     * Drops the work guard (if any) and calls @c io_context::stop(). The
     * workers complete their currently-executing handlers and then exit.
     * Use @ref wait_for_stop() to block until the cycle completes.
     *
     * Safe to call when the pool is already @c stopping or @c stopped: in that
     * case it has no effect. Safe to call from a handler running on the pool
     * itself, and from the stopped-callback (where it is a no-op).
     */
    virtual void stop_async() = 0;

    /**
     * @brief Blocks until the pool reaches the @c stopped state.
     *
     * If called from within the stopped-callback this returns immediately,
     * since the calling thread is the one that finalises the stop transition.
     *
     * @throws std::logic_error if called from one of the pool's worker threads.
     *
     * @warning Without a prior @ref stop_async(), this can wait forever if the
     *          pool has a work guard (see @ref has_guard()).
     */
    virtual void wait_for_stop() const = 0;

    /**
     * @brief Returns whether the pool was constructed with a work guard.
     *
     * The flag is fixed at construction time; it does not reflect whether a
     * guard is currently installed (the guard is dropped while stopping).
     */
    [[nodiscard]] virtual bool has_guard() const = 0;

    /**
     * @brief Returns @c true if the pool is in the @c running state.
     */
    [[nodiscard]] virtual bool is_running() const = 0;

    /**
     * @brief Returns the number of worker threads (fixed at construction).
     */
    [[nodiscard]] virtual size_t worker_count() const = 0;

    /**
     * @brief Returns the current lifecycle state.
     *
     * The value is a snapshot; the state may change before the caller acts on
     * it.
     */
    [[nodiscard]] virtual state_t state() const = 0;

    /** Returns @c true if the calling thread is owned by the pool. */
    [[nodiscard]] virtual bool running_in_pool_thread() const = 0;

    /**
     * @brief Constructs a new pool wrapped in a @c shared_ptr.
     *
     * @param noWorkers          Number of worker threads. If zero, defaults to
     *                           @c std::thread::hardware_concurrency().
     * @param enableGuard        If @c true, the pool installs an
     *                           @c executor_work_guard that keeps the
     *                           @c io_context alive even when no work is
     *                           pending; only @ref stop_async() will then end
     *                           the run cycle.
     * @param onStoppedCallBack  Optional callback invoked once per stop cycle.
     *                           Maybe @c nullptr.
     */
    [[nodiscard]] static std::shared_ptr<io_pool>
    create(size_t noWorkers, bool enableGuard, stopped_cb_t onStoppedCallBack);

  private:
    /* Only the one implementation, so that asio_context() can rely on it */
    friend class detail::io_pool_impl;
    io_pool() = default;
};

}
