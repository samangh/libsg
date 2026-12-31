#include "sg/net/io_pool.h"

#include "sg/net/asio/asio.h"
#include "sg/debug.h"
#include "sg/jthread.h"

#include <atomic>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace sg::net::detail {

class io_pool_impl final : public io_pool {
  public:
    io_pool_impl(size_t noWorkers, bool enableGuard, stopped_cb_t onStoppedCallBack);
    ~io_pool_impl() override;

    bool run() override;
    void restart() override;
    void stop_async() override;
    void wait_for_stop() const override;
    [[nodiscard]] bool has_guard() const override;
    [[nodiscard]] bool is_running() const override;
    [[nodiscard]] size_t worker_count() const override;
    [[nodiscard]] state_t state() const override;
    [[nodiscard]] bool running_in_pool_thread() const override;

    mutable std::mutex m_mutex;
    boost::asio::io_context m_context;

    const size_t m_no_workers;

    /// True from the moment @ref run() claims a cycle until @ref m_cb_thread
    /// has joined the workers and finished the stopped-callback. Whether an
    /// active cycle is processing or winding down is derived from
    /// @c m_context.stopped(); the @c io_context is the single source of truth
    /// for that. Set to @c true only by @ref run(), under @ref m_mutex and
    /// always before the monitor thread is spawned (so the monitor's completing
    /// store of @c false cannot be overwritten).
    std::atomic<bool> m_cycle_active{false};

    const bool m_guard_enabled;
    std::optional<boost::asio::executor_work_guard<boost::asio::io_context::executor_type>> m_guard;

    const stopped_cb_t m_on_stopped_call_back;
    /// ID of @ref m_cb_thread while it is executing the user callback. Used by
    /// @ref run() and @ref wait_for_stop() to detect re-entry from the
    /// callback and avoid self-deadlock.
    std::atomic<std::thread::id> m_cb_thread_id{};

    [[nodiscard]] bool in_stopped_callback() const;

    /// Worker threads driving @ref m_context. Joined by @ref m_cb_thread, not
    /// by the pool itself.
    std::vector<std::jthread> m_workers;

    /// Monitor thread: joins the workers (which blocks until the cycle ends),
    /// runs the user callback, then publishes completion via
    /// @ref m_cycle_active. Must be the last member so that its @c ~jthread
    /// joins before any other member it touches is destroyed.
    std::jthread m_cb_thread;
};

io_pool_impl::io_pool_impl(size_t noWorkers, bool enableGuard, stopped_cb_t onStoppedCallBack)
    : m_context(noWorkers),
      m_no_workers(noWorkers),
      m_guard_enabled(enableGuard),
      m_on_stopped_call_back(std::move(onStoppedCallBack)) {
    // this can never be zero, if as create() will set this to hardware_concurrency()  or 1 if zero
    // is passed
    assert (noWorkers != 0);
}

io_pool_impl::~io_pool_impl() {
    if (running_in_pool_thread()) {
        debug::write_trace("io_pool: ~io_pool() called from one of its own I/O threads");
        std::terminate();
    }

    stop_async();
    wait_for_stop();
}


bool io_pool_impl::run() {
    /* re-entry from inside the stopped-callback would deadlock (run() waits for
     * the cycle to finish, which is finalised by the callback thread itself). */
    if (in_stopped_callback())
        SG_THROW(std::logic_error,
                 "io_pool::run() must not be called from the stopped callback");

    if (running_in_pool_thread())
        SG_THROW(std::logic_error,
                 "io_pool::run() must not be called from one of its own threads");

    /* can't interleave with stop_async() or another run() */
    std::lock_guard lock(m_mutex);

    /* wait out any in-flight cycle. A cycle whose context is still live is
     * healthy — nothing to do. A stopped context means the cycle is winding
     * down (stop_async(), or a guardless pool that ran out of work — possibly
     * so recently that the workers are still inside m_context.run()); handlers
     * posted now would be stranded, so wait for the monitor thread to publish
     * completion and start a fresh cycle. */
    while (m_cycle_active.load(std::memory_order_acquire)) {
        if (!m_context.stopped())
            return false;
        m_cycle_active.wait(true, std::memory_order_acquire);
    }

    m_context.restart();
    if (m_guard_enabled)
        m_guard.emplace(boost::asio::make_work_guard(m_context));

    /* must be set before the monitor thread exists: on an instant drain the
     * monitor's completing store(false) would otherwise be overwritten by this
     * store(true), wedging the pool. */
    m_cycle_active.store(true, std::memory_order_release);

    try {
        m_workers.reserve(m_no_workers);
        for (size_t i = 0; i < m_no_workers; ++i)
            m_workers.emplace_back([this]() { m_context.run(); });

        /* monitor: joining the workers blocks until the cycle ends (stop or
         * natural drain), so no signalling from the workers is needed. Then run
         * the user callback and publish completion. The previous cycle's
         * m_cb_thread (if any) is joined by this move-assignment; it has
         * already published completion. */
        m_cb_thread = std::jthread([this]() {
            m_workers.clear();  // joins all workers

            if (m_on_stopped_call_back) {
                m_cb_thread_id.store(std::this_thread::get_id(),
                                     std::memory_order_release);
                m_on_stopped_call_back.invoke(*this);
                m_cb_thread_id.store(std::thread::id{},
                                     std::memory_order_release);
            }

            m_cycle_active.store(false, std::memory_order_release);
            m_cycle_active.notify_all();
        });

        return true;
    } catch (...) {
        m_guard.reset();
        if (!m_context.stopped())
            m_context.stop();
        m_workers.clear();  // joins any workers that did start

        m_cycle_active.store(false, std::memory_order_release);
        m_cycle_active.notify_all();
        throw;
    }
}

bool io_pool_impl::running_in_pool_thread() const {
    if (in_stopped_callback())
        return true;

    /* io_context::get_executor() is not const-qualified in Boost.Asio, but it doesn't mutate the
     * context, so the const_cast is safe */
    auto& context = const_cast<boost::asio::io_context&>(m_context);
    return context.get_executor().running_in_this_thread();
}

bool io_pool_impl::is_running() const {
    return m_cycle_active.load(std::memory_order_acquire) && !m_context.stopped();
}

size_t io_pool_impl::worker_count() const { return m_no_workers; }

io_pool::state_t io_pool_impl::state() const {
    if (!m_cycle_active.load(std::memory_order_acquire))
        return state_t::stopped;
    return m_context.stopped() ? state_t::stopping : state_t::running;
}

void io_pool_impl::stop_async() {
    /* needs mutex so we don't interleave with run() */
    std::lock_guard lock(m_mutex);

    /* no-op if no cycle is in flight. A cycle already winding down falls
     * through harmlessly: resetting an empty guard and stopping a stopped
     * context both do nothing. */
    if (!m_cycle_active.load(std::memory_order_acquire))
        return;

    m_guard.reset();

    if (!m_context.stopped())
        m_context.stop();
}

void io_pool_impl::wait_for_stop() const {
    /* re-entry from inside the stopped-callback would wait for our own thread to
     * publish completion — return instead; the stop completes once the callback
     * returns. */
    if (in_stopped_callback())
        return;

    /* have this after the above check, because calling wait_for_stop() from the onStopped callback
     * is meant to be supported and a no-op */
    if (running_in_pool_thread())
        SG_THROW(std::logic_error,
                 "io_pool::wait_for_stop() must not be called from one of its own threads");

    while (m_cycle_active.load(std::memory_order_acquire))
        m_cycle_active.wait(true, std::memory_order_acquire);
}

bool io_pool_impl::in_stopped_callback() const {
    return m_cb_thread_id.load(std::memory_order_acquire) == std::this_thread::get_id();
}

bool io_pool_impl::has_guard() const {
    return m_guard_enabled;
}

void io_pool_impl::restart() {
    if (running_in_pool_thread())
        SG_THROW(std::logic_error,
                 "io_pool::restart() must not be called from one of its own threads");

    stop_async();
    wait_for_stop();
    run();
}

} // namespace sg::net::detail

namespace sg::net {

std::shared_ptr<io_pool> io_pool::create(size_t noWorkers, bool enableGuard,
                                         stopped_cb_t onStoppedCallBack) {
    if (noWorkers == 0)
        noWorkers = std::thread::hardware_concurrency();

    // hardware_concurrency() can return zero if the concurrency can't be calcualted, in which case
    // we'll just set this to 1
    if (noWorkers == 0)
        noWorkers = 1;
    return std::make_shared<detail::io_pool_impl>(noWorkers, enableGuard,
                                                  std::move(onStoppedCallBack));
}

boost::asio::io_context& asio_context(io_pool& pool) {
    return static_cast<detail::io_pool_impl&>(pool).m_context;
}

} // namespace sg::net
