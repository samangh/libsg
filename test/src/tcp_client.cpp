#include <boost/asio.hpp>
#include <catch2/catch_test_macros.hpp>
#include <sg/jthread.h>
#include <sg/random.h>
#include <sg/net/tcp_client.h>
#include <sg/net/tcp_native.h>
#include <sg/net/tcp_server.h>

#include "helpers.h"

#include <atomic>
#include <future>
#include <chrono>
#include <limits>
#include <semaphore>
#include <thread>

using namespace sg::net;

// port 55555 can't be used on macOS!
static end_point ep("127.0.0.1", 4444);

TEST_CASE("tcp_client: check connect", "[sg::net::tcp_client]") {
    std::string msg = "hello";
    std::string expectedEcho = "hellohello";
    std::string result;
    std::binary_semaphore can_stop{0};

    /* tcp_server: echo back the message twice */
    tcp_server::session_data_available_cb_t on_data =
        [](tcp_server& srv, tcp_server::session_id_t sess, const std::byte* dat, size_t size) {
            auto echo = std::string((char*)dat, size) + std::string((char*)dat, size);
            srv.write(sess, echo.c_str(), echo.size());
        };

    sg::net::tcp_server server;
    tcp_server::CallBacks callbacks;
    callbacks.OnSessionDataAvailable = on_data;
    server.start({ep}, callbacks);

    /* client: collect echo response */
    tcp_session::Callbacks::OnDataAvailable onClientdata = [&](tcp_session&, const std::byte* dat, size_t size) {
        result = std::string((char*)dat, size);
        can_stop.release();
    };

    auto client  = tcp_client();
    client.connect(ep, onClientdata, nullptr);
    client.session().write(msg);

    // wait until we have readback
    can_stop.acquire();

    client.session().stop_async();
    client.session().wait_until_stopped();

    REQUIRE(result == expectedEcho);
}

TEST_CASE("tcp_client: check disconnect()", "[sg::net::tcp_client]") {
    std::binary_semaphore can_stop{0};

    tcp_server server;
    tcp_server::CallBacks callbacks;
    callbacks.OnDisconnected = [&](tcp_server&, tcp_server::session_id_t,
                                   std::exception_ptr) { can_stop.release(); };

    server.start({ep}, callbacks);

    auto client  = tcp_client();
    client.connect(ep, nullptr, nullptr);
    client.session().write("hello");
    client.disconnect();

    // wait until we have readback
    can_stop.acquire();
}

TEST_CASE("tcp_client: check destructor of unused client", "[sg::net::tcp_client]") {
    tcp_client client;
}

TEST_CASE("tcp_client: rejects a pool without a work guard", "[sg::net::tcp_client]") {
    REQUIRE_THROWS_AS(tcp_client(asio_io_pool::create(1, false, nullptr)), std::invalid_argument);
    REQUIRE_NOTHROW(tcp_client(asio_io_pool::create(1, true, nullptr)));
}

TEST_CASE("tcp_client: check that you can't connect twice", "[sg::net::tcp_client]") {
    using namespace sg::net;

    auto client = tcp_client();
    client.connect(end_point("8.8.8.8", 53), nullptr, nullptr);
    REQUIRE_THROWS(client.connect(end_point("8.8.8.8", 53), nullptr, nullptr));
}

TEST_CASE("tcp_client: check multiple reconnections", "[sg::net::tcp_client]") {
    /* This normally finishes in a few tens of milliseconds. It has been seen to hang once in CI
     * (gcc/static/release), consuming the whole 20-minute job budget in silence; it could not be
     * reproduced locally in ~745 runs (multi-core, single-core-pinned, and under CPU load), so the
     * trigger is not yet pinned down. The watchdog bounds any recurrence: it aborts with a message
     * (and a core) in seconds instead of hanging the runner, turning a silent stall into a signal.
     *
     * See https://github.com/samangh/libsg/issues/42
     */
    scoped_deadline watchdog("DEADLOCK: tcp_client multiple-reconnections test stalled",
                             std::chrono::seconds(120));

    const int noClients              = 5;
    const int noConnectiosnPerClient = 100;

    std::atomic<int> connections{0};
    std::atomic<int> disconnections{0};

    tcp_server::CallBacks callbacks;
    callbacks.OnSessionCreated = [&](tcp_server&, tcp_server::session_id_t) { ++connections; };

    callbacks.OnDisconnected = [&](tcp_server&, tcp_server::session_id_t,
                                   std::exception_ptr) { ++disconnections; };

    tcp_server server;
    server.start({ep}, callbacks);

    tcp_session::options_t options;

    for (auto k = 0; k < noClients; k++) {
        auto client = tcp_client();
        for (int i = 0; i < noConnectiosnPerClient; ++i) {
            client.connect(ep, nullptr, nullptr,nullptr, options);
            client.disconnect();

#ifdef _WIN32
            // Windows doesn't like too many immediate connections/disconnections from the same
            // port pair
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
#endif
        }
     }

    const int expected = noClients * noConnectiosnPerClient;

    /* connect() returns once the TCP handshake is complete, which can be before the server has
     * accepted the connection -- it may still be sitting in the listen backlog. stop_async()
     * closes the acceptor and discards whatever has not been accepted, so stopping the instant
     * the last connect() returns can lose the tail of the run (this test used to fail roughly
     * once in thirty with a count one short).
     *
     * So wait for the server to report every connection before stopping. The wait is bounded, so
     * a genuine regression still fails the REQUIRE below rather than hanging. */
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (connections.load() < expected && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    server.stop_async();
    server.future_get_once();

    REQUIRE(connections == expected);

    /* no separate wait needed for this one: future_get_once() does not return until every session
     * has finished and its OnDisconnected callback has run. */
    REQUIRE(disconnections == expected);
}

TEST_CASE("tcp_client: check multiple disconnects are OK", "[sg::net::tcp_client]") {
    using namespace sg::net;

    auto client = tcp_client();
    client.connect(end_point("8.8.8.8", 53), nullptr, nullptr);

    client.disconnect();
    client.disconnect();
}

TEST_CASE("tcp_client: check disconnect() without connect() is OK", "[sg::net::tcp_client]") {
    using namespace sg::net;

    auto client = tcp_client();
    client.disconnect();
    client.disconnect();
}


TEST_CASE("tcp_client: set_keepalive(...)", "[sg::net::tcp_client]") {
    using namespace sg::net;

    auto client = tcp_client();
    client.connect(end_point("8.8.8.8", 53), nullptr, nullptr);

    unsigned outsideRange = (unsigned)std::numeric_limits<int>::max() + 1;

    // Check range errors

    REQUIRE_THROWS(client.session().set_keepalive(keepalive_t{
        .enable = true, .idle_seconds = outsideRange, .interval_seconds = 1, .count = 5}));
    REQUIRE_THROWS(client.session().set_keepalive(keepalive_t{
        .enable = true, .idle_seconds = 1, .interval_seconds = outsideRange, .count = 5}));
    REQUIRE_THROWS(client.session().set_keepalive(keepalive_t{
        .enable = true, .idle_seconds = 1, .interval_seconds = 1, .count = outsideRange}));
}

TEST_CASE("tcp_client: set_timeout(...)", "[sg::net::tcp_client]") {
    using namespace sg::net;

    auto client = tcp_client();
    client.connect(end_point("8.8.8.8", 53), nullptr, nullptr);

    client.session().set_timeout(100);
}

TEST_CASE("tcp_client: test that connect(...) will timeout", "[sg::net::tcp_client]") {
    using namespace sg::net;

    auto client = tcp_client();

    tcp_session::options_t options;
    options.connection_timeout_msec=500;
    REQUIRE_THROWS(client.connect(end_point("87.5.66.1", 53), nullptr, nullptr, nullptr, options));
}

TEST_CASE("tcp_client: set recv_buffer_size via options", "[sg::net::tcp_client]") {
    using namespace sg::net;

    tcp_session::options_t options;
    options.recv_buffer_size = 16384;

    tcp_server server;
    server.start({ep}, tcp_server::CallBacks{});

    auto client = tcp_client();
    client.connect(ep, nullptr, nullptr, nullptr, options);

    /* exact, not >=: the getter reports the application-visible size, so it matches what was
     * asked for unless the kernel clamped it -- and 16384 is inside every sane kernel's range */
    auto actual = sg::net::native::get_recv_buffer_size(client.session().native_handle());
    REQUIRE(actual == 16384);
}

TEST_CASE("tcp_client: set send_buffer_size via options", "[sg::net::tcp_client]") {
    using namespace sg::net;

    tcp_session::options_t options;
    options.send_buffer_size = 16384;

    tcp_server server;
    server.start({ep}, tcp_server::CallBacks{});

    auto client = tcp_client();
    client.connect(ep, nullptr, nullptr, nullptr, options);

    auto actual = sg::net::native::get_send_buffer_size(client.session().native_handle());
    REQUIRE(actual == 16384);
}

TEST_CASE("tcp_client: client disconnects when destructed (with shared asio_io_pool)",
          "[sg::net::tcp_client]") {
    using namespace sg::net;

    std::binary_semaphore serverDisconnSem{0};
    std::binary_semaphore clientDisconnSem{0};

    // Crate io pool
    auto pool = asio_io_pool::create(1, true, nullptr);
    pool->run();

    // server
    tcp_server server;
    tcp_server::CallBacks cbs;
    cbs.OnDisconnected = [&](tcp_server&, tcp_server::session_id_t, std::exception_ptr) {
        serverDisconnSem.release();
    };
    server.start({ep}, cbs);

    // client
    {
        auto client = tcp_client(pool);
        tcp_session::Callbacks::OnDisconnected onDisconnected = [&](tcp_session&, std::exception_ptr) {
            clientDisconnSem.release();
        };
        client.connect(ep, nullptr, onDisconnected, {});
    }

    // wait for destructor
    serverDisconnSem.acquire();
    clientDisconnSem.acquire();
}

namespace {
/** What connect_async() reported: whether onNegotiated ran, and onDisconnected's exception. */
struct async_result {
    std::promise<void> connected; // set from onNegotiated, i.e. once the session is usable
    std::promise<std::exception_ptr> disconnected;

    tcp_session::Callbacks::OnNegotiated on_negotiated() {
        return [this](tcp_session&) { connected.set_value(); };
    }
    tcp_session::Callbacks::OnDisconnected on_disconnected() {
        return [this](tcp_session&, std::exception_ptr e) { disconnected.set_value(e); };
    }
};

const auto async_wait = std::chrono::seconds(5);
} // namespace

TEST_CASE("tcp_client: connect_async(...) reports the connection, then the disconnection",
          "[sg::net::tcp_client]") {
    std::binary_semaphore echoed{0};
    tcp_server server;
    tcp_server::CallBacks callbacks;
    callbacks.OnSessionDataAvailable = [](tcp_server& srv, tcp_server::session_id_t sess,
                                          const std::byte* dat, size_t size) {
        srv.write(sess, dat, size);
    };
    server.start({ep}, callbacks);

    async_result result;
    auto connected = result.connected.get_future();
    auto disconnected = result.disconnected.get_future();
    tcp_client client;
    client.connect_async(
        ep, tcp_session::Callbacks{
                .onNegotiated    = result.on_negotiated(),
                .onDisconnected  = result.on_disconnected(),
                .onDataAvailable = [&](tcp_session&, const std::byte*, size_t) {
                    echoed.release();
                }});

    REQUIRE(connected.wait_for(async_wait) == std::future_status::ready);
    REQUIRE(client.is_connected());
    client.session().write("hello");
    REQUIRE(echoed.try_acquire_for(async_wait));

    client.disconnect();
    REQUIRE(disconnected.wait_for(async_wait) == std::future_status::ready);
    CHECK(disconnected.get() == nullptr);
    CHECK_FALSE(client.is_connected());
}

TEST_CASE("tcp_client: connect_async(...) reports a refused connection through onDisconnected",
          "[sg::net::tcp_client]") {
    async_result result;
    auto connected = result.connected.get_future();
    auto disconnected = result.disconnected.get_future();
    tcp_client client;
    client.connect_async(end_point("127.0.0.1", 4445),
                         tcp_session::Callbacks{.onNegotiated   = result.on_negotiated(),
                                                .onDisconnected = result.on_disconnected()});
    // nothing listens on 4445

    REQUIRE(disconnected.wait_for(async_wait) == std::future_status::ready);
    CHECK_THROWS_AS(std::rethrow_exception(disconnected.get()), boost::system::system_error);
    CHECK(connected.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
    CHECK_FALSE(client.is_connected());
}

TEST_CASE("tcp_client: connect_async(...) will timeout", "[sg::net::tcp_client]") {
    async_result result;
    auto disconnected = result.disconnected.get_future();
    tcp_session::options_t options;
    options.connection_timeout_msec = 300;
    tcp_client client;
    client.connect_async(end_point("87.5.66.1", 53),
                         tcp_session::Callbacks{.onNegotiated   = result.on_negotiated(),
                                                .onDisconnected = result.on_disconnected()},
                         options);

    REQUIRE(disconnected.wait_for(async_wait) == std::future_status::ready);
    CHECK_THROWS_AS(std::rethrow_exception(disconnected.get()), sg::exceptions::net::time_out);
}

TEST_CASE("tcp_client: can't connect while connect_async(...) is in progress",
          "[sg::net::tcp_client]") {
    tcp_session::options_t options;
    options.connection_timeout_msec = 300;
    tcp_client client;
    client.connect_async(end_point("87.5.66.1", 53), {}, options);
    CHECK_FALSE(client.is_connected());
    CHECK_THROWS_AS(client.connect_async(end_point("87.5.66.1", 53), {}), std::runtime_error);
    CHECK_THROWS_AS(client.connect(end_point("87.5.66.1", 53), nullptr, nullptr),
                    std::runtime_error);
}

TEST_CASE("tcp_client: destructor waits for connect_async(...) to end", "[sg::net::tcp_client]") {
    std::atomic<bool> reported{false};
    tcp_session::options_t options;
    options.connection_timeout_msec = 300;
    {
        tcp_client client;
        client.connect_async(end_point("87.5.66.1", 53),
                             tcp_session::Callbacks{.onDisconnected =
                                                        [&](tcp_session&, std::exception_ptr) {
                                                            reported = true;
                                                        }},
                             options);
    }
    CHECK(reported);
}

TEST_CASE("tcp_client: connect_async(...) from the only thread of a shared pool",
          "[sg::net::tcp_client]") {
    tcp_server server;
    server.start({ep}, tcp_server::CallBacks{});

    auto pool = asio_io_pool::create(1, true, nullptr);
    pool->run();
    async_result result;
    auto connected = result.connected.get_future();
    tcp_client client(pool);

    // connects and starts the session on the same worker: must not block it
    boost::asio::post(pool->context(), [&] {
        client.connect_async(ep, tcp_session::Callbacks{.onNegotiated = result.on_negotiated()});
    });

    REQUIRE(connected.wait_for(async_wait) == std::future_status::ready);
    CHECK(client.is_connected());
    client.disconnect();
}

TEST_CASE("tcp_client: connect_async(...) takes a Callbacks struct", "[sg::net::tcp_client]") {
    std::binary_semaphore echoed{0};
    tcp_server server;
    tcp_server::CallBacks srvCallbacks;
    srvCallbacks.OnSessionDataAvailable = [](tcp_server& srv, tcp_server::session_id_t sess,
                                             const std::byte* dat, size_t size) {
        srv.write(sess, dat, size);
    };
    server.start({ep}, srvCallbacks);

    std::atomic<bool> connectedRan{false};
    std::atomic<bool> connectedRanFirst{false};
    std::promise<void> negotiated;
    auto negotiatedFuture = negotiated.get_future();
    std::promise<std::exception_ptr> disconnected;
    auto disconnectedFuture = disconnected.get_future();

    tcp_client client;
    client.connect_async(
        ep, tcp_session::Callbacks{
                .onConnected  = [&](tcp_session&) { connectedRan = true; },
                .onNegotiated =
                    [&](tcp_session&) {
                        connectedRanFirst = connectedRan.load();
                        negotiated.set_value();
                    },
                .onDisconnected =
                    [&](tcp_session&, std::exception_ptr ex) { disconnected.set_value(ex); },
                .onDataAvailable =
                    [&](tcp_session&, const std::byte*, size_t) { echoed.release(); }});

    REQUIRE(negotiatedFuture.wait_for(async_wait) == std::future_status::ready);
    CHECK(connectedRanFirst); // onConnected is the bare TCP connection, so it runs first
    REQUIRE(client.is_connected());

    client.session().write("hello");
    REQUIRE(echoed.try_acquire_for(async_wait));

    client.disconnect();
    REQUIRE(disconnectedFuture.wait_for(async_wait) == std::future_status::ready);
    CHECK(disconnectedFuture.get() == nullptr);
    CHECK_FALSE(client.is_connected());
}
