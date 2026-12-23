#include <catch2/catch_test_macros.hpp>

#include "helpers.h"
#include "sg/debug.h"
#include <sg/net/asio.h>
#include <sg/net/tcp_client.h>
#include <sg/net/tcp_server.h>

#include <boost/asio.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <ctime>
#include <memory>
#include <mutex>
#include <semaphore>
#include <stdexcept>
#include <string>
#include <thread>

#if defined(_WIN32)
    #include <winsock2.h>
#else
    #include <sys/socket.h>
#endif

using namespace sg::net;

// port 55555 can't be used on macOS!
static end_point ep("127.0.0.1", 4444);

/* reads whatever is currently available on the session's socket */
static std::string read_native(tcp_session& session) {
    char buff[128];
    auto count = ::recv(session.native_handle(), buff, static_cast<int>(sizeof(buff)), 0);
    if (count <= 0)
        return {};
    return std::string(buff, static_cast<size_t>(count));
}

TEST_CASE("tcp_session: throwing onDisconnected, close driven by the user",
          "[sg::net::tcp_session]") {
    redirect_sg_log_trace redirect;
    tcp_server server;
    server.start({ep}, {});

    std::atomic_int disconnections{0};
    tcp_session::Callbacks::OnDisconnected onDisconnected = [&](tcp_session&, std::exception_ptr) {
        ++disconnections;
        throw std::runtime_error("boom (this is expected, ignore)");
    };

    tcp_client client;
    client.connect(ep, nullptr, onDisconnected);
    client.disconnect();

    REQUIRE(disconnections == 1);
    REQUIRE(client.session().state() == tcp_session::state_t::stopped);
    REQUIRE_FALSE(client.is_connected());
}

TEST_CASE("tcp_session: throwing onDisconnected, close driven by a callback on server",
          "[sg::net::tcp_session]") {
    redirect_sg_log_trace redirect;
    tcp_server::CallBacks serverCbs;
    serverCbs.OnSessionDataAvailable = [](tcp_server& s, tcp_server::session_id_t id,
                                          const std::byte*, size_t) { s.disconnect(id); };

    tcp_server server;
    server.start({ep}, serverCbs);

    std::atomic_int disconnections{0};
    tcp_session::Callbacks::OnDisconnected onDisconnected = [&](tcp_session&, std::exception_ptr) {
        ++disconnections;
        throw std::runtime_error("boom (this is expected, ignore)");
    };

    tcp_client client;
    client.connect(ep, nullptr, onDisconnected);

    auto& session = client.session();
    session.write("hello");

    session.wait_until_stopped();
    REQUIRE(disconnections == 1);
    REQUIRE_FALSE(session.is_connected());
}

TEST_CASE("tcp_session: dont_read, the callback reads the native handle","[sg::net::tcp_session]") {
    std::mutex mutex;
    std::string received;

    std::atomic<bool> callbackParametersBad {false};
    std::binary_semaphore dataWasReadByUs {false};

    /* server */
    tcp_server::CallBacks serverCbs;
    serverCbs.OnSessionCreated = [](tcp_server& s, tcp_server::session_id_t id) {
        s.write(id, "hello");
    };

    tcp_server server;
    server.start({ep}, serverCbs);

    /* setup client */
    tcp_session::Callbacks::OnDataAvailable onData = [&](tcp_session& s, const std::byte* data,
                                                        size_t size) {
        /* check the callback parameters are ok */
        if (data != nullptr || size != 0)
            callbackParametersBad = true;

        std::lock_guard lock(mutex);
        received += read_native(s);

        if (received == "hello")
            dataWasReadByUs.release();
    };

    tcp_session::options_t options;
    options.dont_read = true;

    tcp_client client;
    client.connect(ep, onData, nullptr, nullptr, options);

    /* check */
    dataWasReadByUs.acquire();
    REQUIRE(callbackParametersBad == false);

    client.disconnect();
}

TEST_CASE("tcp_session: dont_read detects the peer disconnecting", "[sg::net::tcp_session]") {
    std::atomic<tcp_server::session_id_t> sessionId{0};
    std::binary_semaphore sessionCreated{false};

    std::atomic<int> disconnections{0};
    std::atomic<bool> exceptionReported{false};
    std::atomic<bool> dataCbCalled {false};

    /* server */
    tcp_server::CallBacks serverCbs;
    serverCbs.OnSessionCreated = [&](tcp_server&, tcp_server::session_id_t id) {
        sessionId = id;
        sessionCreated.release();
    };

    tcp_server server;
    server.start({ep}, serverCbs);

    /* client */
    tcp_session::Callbacks::OnDisconnected onDisconnected = [&](tcp_session&,
                                                               std::exception_ptr ex) {
        exceptionReported = (ex != nullptr);
        ++disconnections;
    };

    tcp_session::Callbacks::OnDataAvailable onData = [&](tcp_session&, const std::byte*, size_t) {
        dataCbCalled = true;
    };

    tcp_session::options_t options;
    options.dont_read = true;

    tcp_client client;
    client.connect(ep, onData, onDisconnected, nullptr, options);

    // Wait for connection
    sessionCreated.acquire();

    // Disconnect
    server.stop_async();
    server.future_get_once();

    client.session().wait_until_stopped();

    REQUIRE(disconnections == 1);
    REQUIRE(dataCbCalled == false);
    REQUIRE(exceptionReported);
}


TEST_CASE("tcp_session: run_in_executor() returns the result, and rethrows",
          "[sg::net::tcp_session]") {
    tcp_server server;
    server.start({ep}, {});

    tcp_client client;
    client.connect(ep, nullptr, nullptr);
    auto& session = client.session();

    REQUIRE(session.run_in_executor([&] { return session.running_in_io_thread(); }));
    REQUIRE(session.run_in_executor([] { return std::string("result"); }) == "result");

    /* a reference result comes back as a copy */
    int value = 1;
    REQUIRE(session.run_in_executor([&]() -> int& { return value; }) == 1);
    REQUIRE_THROWS_AS(session.run_in_executor([] { throw std::domain_error("thrown"); }),
                      std::domain_error);
}

TEST_CASE("tcp_session: dont_read requires an OnDataAvailable callback", "[sg::net::tcp_session]") {
    tcp_server server;
    server.start({ep}, {});

    tcp_session::options_t options;
    options.dont_read = true;

    tcp_client client;
    REQUIRE_THROWS_AS(client.connect(ep, nullptr, nullptr, nullptr, options), std::invalid_argument);
    REQUIRE_FALSE(client.is_connected());
}

TEST_CASE("tcp_session: throwing onDisconnected, close driven by callback on client",
          "[sg::net::tcp_session]") {
    redirect_sg_log_trace redirect;
    tcp_server::CallBacks serverCbs;
    serverCbs.OnSessionDataAvailable = [](tcp_server& s, tcp_server::session_id_t id,
                                          const std::byte* data, size_t size) {
        s.session(id)->write(data, size);
    };

    tcp_server server;
    server.start({ep}, serverCbs);

    tcp_session::Callbacks::OnDataAvailable onData = [](tcp_session& s, const std::byte*, size_t) {
        s.stop_async();
    };

    std::atomic_int disconnections{0};
    tcp_session::Callbacks::OnDisconnected onDisconnected = [&](tcp_session&, std::exception_ptr) {
        ++disconnections;
        throw std::runtime_error("boom (this is expected, ignore)");
    };

    tcp_client client;
    client.connect(ep, onData, onDisconnected);

    auto& session = client.session();
    session.write("hello");

    session.wait_until_stopped();
    REQUIRE(disconnections == 1);
    REQUIRE_FALSE(session.is_connected());
}

TEST_CASE("tcp_session: running_in_io_thread() sees sibling sessions on the same pool",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("DEADLOCK: blocking call on a sibling session sharing one pool",
                             std::chrono::seconds(10));

    /* echo server, so that client a's OnDataAvailable fires on demand */
    tcp_server::CallBacks serverCbs;
    serverCbs.OnSessionDataAvailable = [](tcp_server& s, tcp_server::session_id_t id,
                                          const std::byte* data, size_t size) {
        s.session(id)->write(data, size);
    };

    tcp_server server;
    server.start({ep}, serverCbs);

    /* one worker, shared by both clients: a's callback occupies the pool's only thread */
    auto pool = asio_io_pool::create(1, true, nullptr);
    pool->run();

    tcp_client a(pool);
    tcp_client b(pool);

    std::atomic<bool> ownStrand{false};
    std::atomic<bool> siblingSession{false};
    std::atomic<bool> disconnectRefused{false};
    std::binary_semaphore done{0};

    b.connect(ep, nullptr, nullptr);

    a.connect(
        ep,
        [&](tcp_session& sess, const std::byte*, size_t) {
            ownStrand      = sess.running_in_io_thread();
            siblingSession = b.session().running_in_io_thread();

            /* b's teardown has to run on the very worker we are occupying, so waiting for it here
             * must be refused rather than attempted */
            try {
                b.disconnect();
            } catch (const std::logic_error&) {
                disconnectRefused = true;
            }

            done.release();
        },
        nullptr);

    a.session().write("ping");
    done.acquire();

    REQUIRE(ownStrand);       // our own strand: true before and after the widening
    REQUIRE(siblingSession);  // the sibling's strand: only true once the guard is pool-wide
    REQUIRE(disconnectRefused);
}

TEST_CASE("tcp_session: stop_async_force() does not wait for an in-flight write",
          "[sg::net::tcp_session]") {
    constexpr unsigned timeout_msec = 2000;
    scoped_deadline watchdog("stop_async_force() blocked on an in-flight write",
                             std::chrono::seconds(20));

    /* A deaf peer: accepts the connection and never reads from it. The small receive buffer is set
     * on the acceptor so the accepted socket inherits it, which keeps the amount we have to write
     * before the peer's window closes small. */
    end_point peer_ep("127.0.0.1", 4455);
    boost::asio::io_context peer_ctx;
    boost::asio::ip::tcp::acceptor acceptor(
        peer_ctx, {boost::asio::ip::make_address(peer_ep.ip), peer_ep.port});
    acceptor.set_option(boost::asio::socket_base::receive_buffer_size(2048));
    boost::asio::ip::tcp::socket peer(peer_ctx);

    std::exception_ptr disconnect_ex;
    tcp_session::Callbacks::OnDisconnected onDisc = [&](tcp_session&, std::exception_ptr ex) {
        disconnect_ex = ex;
    };

    tcp_client client;
    {
        std::jthread accepting([&] { acceptor.accept(peer); });
        client.connect(peer_ep, nullptr, onDisc,
                       nullptr, {.timeout_msec = timeout_msec, .send_buffer_size = 4096});
    }

    /* Far more than the send buffer plus the peer's receive window, so async_write cannot
     * complete and writer() is left parked on it. */
    client.session().write(std::string(8u << 20, 'x'));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    const auto start = std::chrono::steady_clock::now();
    client.session().stop_async_force();
    client.session().wait_until_stopped();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);

    /* stop_async() would have waited out timeout_msec here; the generous bound keeps this from
     * being a timing-sensitive test while still failing loudly if the write is drained. */
    CAPTURE(elapsed.count());
    REQUIRE(elapsed < std::chrono::milliseconds(timeout_msec / 4));

    // abandoning the write is not an error: the disconnection is still reported as clean
    REQUIRE(disconnect_ex == nullptr);

    peer.close();
}

TEST_CASE("tcp_session: start() can only be called once", "[sg::net::tcp_session]") {
    tcp_server server;
    server.start({ep}, {});

    std::atomic_int disconnections{0};
    tcp_session::Callbacks::OnDisconnected onDisconnected = [&](tcp_session&, std::exception_ptr) {
        ++disconnections;
    };

    tcp_client client;
    client.connect(ep, nullptr, onDisconnected);

    /* while the session is still running */
    REQUIRE_THROWS_AS(client.session().start(), std::logic_error);
    REQUIRE(client.session().state() == tcp_session::state_t::running);
    REQUIRE(client.is_connected());
    REQUIRE(disconnections == 0);

    client.disconnect();
    REQUIRE(disconnections == 1);

    /* and once it has stopped -- the case the state machine cannot catch on its own. The guard is
     * checked before start() looks at any state, so it holds however the session came to stop. */
    REQUIRE_THROWS_AS(client.session().start(), std::logic_error);
    REQUIRE(client.session().state() == tcp_session::state_t::stopped);
    REQUIRE(disconnections == 1);
}


TEST_CASE("tcp_session: is_connected() is false once a stop has been requested",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("is_connected()/stop_requested test stalled");

    boost::asio::io_context ctx;
    boost::asio::ip::tcp::acceptor acceptor(
        ctx, boost::asio::ip::tcp::endpoint(boost::asio::ip::make_address(ep.ip), ep.port));

    /* the accepted socket inherits this, so the peer's receive window stays tiny and a couple of
     * MB is already more than both ends can hold */
    acceptor.set_option(boost::asio::socket_base::receive_buffer_size(4096));

    boost::asio::ip::tcp::socket peer(ctx);
    std::thread acc([&] { acceptor.accept(peer); });

    tcp_client client;
    client.connect(ep, nullptr, nullptr, nullptr, {.timeout_msec = 30000, .send_buffer_size = 4096});
    acc.join();

    REQUIRE(client.session().state() == tcp_session::state_t::running);
    REQUIRE(client.session().is_connected());

    /* the peer never reads, so this write stays in flight and the graceful stop cannot complete:
     * the session is parked in stop_requested */
    for (int i = 0; i < 8; ++i)
        client.session().write(std::string(256u << 10, 'x'));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    client.session().stop_async();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    REQUIRE(client.session().state() == tcp_session::state_t::stop_requested);
    REQUIRE_FALSE(client.session().is_connected());

    // and the predicate agrees with what write() actually does in that state
    REQUIRE_THROWS(client.session().write("more"));

    client.session().stop_async_force();
    client.session().wait_until_stopped();
    peer.close();
}

TEST_CASE("tcp_client: disconnect() waits out a teardown already in progress",
          "[sg::net::tcp_client]") {
    scoped_deadline watchdog("disconnect() did not wait for the teardown to finish");

    boost::asio::io_context ctx;
    boost::asio::ip::tcp::acceptor acceptor(
        ctx, boost::asio::ip::tcp::endpoint(boost::asio::ip::make_address(ep.ip), ep.port));

    /* the accepted socket inherits this, so the peer's receive window stays tiny and a couple of
     * MB is already more than both ends can hold. Queueing that little is near-instant, which
     * matters: the writer's timeout starts on the *first* write, so queueing bulk data (say
     * 8 x 64MB, which a Debug/sanitizer build takes over a second to allocate and copy) races the
     * timeout and the session is torn down while we are still writing to it */
    acceptor.set_option(boost::asio::socket_base::receive_buffer_size(4096));

    boost::asio::ip::tcp::socket peer(ctx);
    std::thread acc([&] { acceptor.accept(peer); });

    tcp_client client;
    client.connect(ep, nullptr, nullptr, nullptr, {.timeout_msec = 1000, .send_buffer_size = 4096});
    acc.join();

    /* the peer never reads, so this write stays in flight and the graceful stop cannot complete */
    for (int i = 0; i < 8; ++i)
        client.session().write(std::string(256u << 10, 'x'));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    client.session().stop_async();
    REQUIRE(client.session().state() == tcp_session::state_t::stop_requested);
    REQUIRE_FALSE(client.session().is_connected()); // already past running

    /* must still block until the session is genuinely stopped, which the in-flight write only
     * lets happen once it hits timeout_msec */
    client.disconnect();
    REQUIRE(client.session().state() == tcp_session::state_t::stopped);

    peer.close();
}

TEST_CASE("tcp_session: pending_bytes() drains to zero", "[sg::net::tcp_session]") {
    scoped_deadline watchdog("pending_bytes() never drained");

    tcp_server server;
    server.start({ep}, {});

    tcp_client client;
    client.connect(ep, nullptr, nullptr);

    auto& session = client.session();
    REQUIRE(session.pending_bytes() == 0);

    session.write(std::string(1u << 20, 'x'));
    while (session.pending_bytes() != 0)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    client.disconnect();
}

TEST_CASE("tcp_session: pending_bytes() counts what the peer has not taken",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("pending_bytes() test did not finish");

    constexpr size_t size = 8u << 20;

    // a deaf peer, so nothing we write can be handed over in full
    end_point peer_ep("127.0.0.1", 4456);
    boost::asio::io_context peer_ctx;
    boost::asio::ip::tcp::acceptor acceptor(
        peer_ctx, {boost::asio::ip::make_address(peer_ep.ip), peer_ep.port});
    acceptor.set_option(boost::asio::socket_base::receive_buffer_size(2048));
    boost::asio::ip::tcp::socket peer(peer_ctx);

    tcp_client client;
    {
        std::jthread accepting([&] { acceptor.accept(peer); });
        client.connect(peer_ep, nullptr, nullptr, nullptr, {.timeout_msec = 0, .send_buffer_size = 4096});
    }

    auto& session = client.session();
    REQUIRE(session.pending_bytes() == 0);

    session.write(std::string(size, 'x'));
    REQUIRE(session.pending_bytes() == size);

    // the data is dropped rather than sent, so it stays counted
    session.stop_async_force();
    session.wait_until_stopped();
    REQUIRE(session.pending_bytes() == size);

    peer.close();
}

TEST_CASE("tcp_session: write() refuses data at the high-water mark", "[sg::net::tcp_session]") {
    scoped_deadline watchdog("write() never reached the high-water mark");

    constexpr size_t chunk = 64u << 10;
    constexpr size_t mark = 512u << 10;

    end_point peer_ep("127.0.0.1", 4457);
    boost::asio::io_context peer_ctx;
    boost::asio::ip::tcp::acceptor acceptor(
        peer_ctx, {boost::asio::ip::make_address(peer_ep.ip), peer_ep.port});
    acceptor.set_option(boost::asio::socket_base::receive_buffer_size(2048));
    boost::asio::ip::tcp::socket peer(peer_ctx);

    tcp_client client;
    {
        std::jthread accepting([&] { acceptor.accept(peer); });
        client.connect(peer_ep, nullptr, nullptr,
                       nullptr, {.timeout_msec = 0,
                        .send_buffer_size = 4096,
                        .write_high_water_mark = mark});
    }

    auto& session = client.session();

    bool refused = false;
    for (int i = 0; i < 64 && !refused; ++i)
        try {
            session.write(std::string(chunk, 'x'));
        } catch (const sg::exceptions::net::buffer_full&) {
            refused = true;
        }

    REQUIRE(refused);

    // a refused write is not fatal to the session
    REQUIRE(session.is_connected());

    session.stop_async_force();
    session.wait_until_stopped();
    peer.close();
}

/* A peer that accepts the connection and never reads from it, with a small receive window, so a
 * large write cannot complete and the session's drain stalls. */
struct deaf_peer {
    explicit deaf_peer(port_t port)
        : ep("127.0.0.1", port),
          acceptor(ctx, {boost::asio::ip::make_address(ep.ip), ep.port}) {
        acceptor.set_option(boost::asio::socket_base::receive_buffer_size(2048));
    }

    /* Connects `client` to this peer with `options` */
    void connect(tcp_client& client, tcp_session::Callbacks::OnDisconnected onDisc,
                 tcp_session::options_t options) {
        std::jthread accepting([&] { acceptor.accept(socket); });
        options.send_buffer_size = 4096;
        client.connect(ep, nullptr, std::move(onDisc), nullptr, options);
    }

    end_point ep;
    boost::asio::io_context ctx;
    boost::asio::ip::tcp::acceptor acceptor;
    boost::asio::ip::tcp::socket socket{ctx};
};

TEST_CASE("tcp_session: a graceful stop whose drain times out reports it",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("a stalled drain never timed out");

    std::exception_ptr disconnect_ex;
    deaf_peer peer(4460);
    tcp_client client;
    peer.connect(client, [&](tcp_session&, std::exception_ptr ex) { disconnect_ex = ex; },
                 {.timeout_msec = 300});

    /* stop_async() straight after write(), so that the write's timeout can only fire during the
     * drain: a stall before it would let the timeout fire while still running, which also reports
     * time_out, and the test would pass without exercising the drain at all. */
    auto& session = client.session();
    session.write(std::string(8u << 20, 'x'));
    session.stop_async();
    REQUIRE(session.state() == tcp_session::state_t::stop_requested);
    session.wait_until_stopped();

    // the data never went, so the stop was not clean
    REQUIRE(session.pending_bytes() != 0);
    REQUIRE(disconnect_ex != nullptr);
    REQUIRE_THROWS_AS(std::rethrow_exception(disconnect_ex), sg::exceptions::net::time_out);

    // last_error() reports the same thing OnDisconnected was handed
    REQUIRE(session.last_error() == disconnect_ex);
}

TEST_CASE("tcp_session: a graceful stop whose peer resets mid-drain reports it",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("a drain whose peer went away never finished");

    std::exception_ptr disconnect_ex;
    deaf_peer peer(4461);
    tcp_client client;
    peer.connect(client, [&](tcp_session&, std::exception_ptr ex) { disconnect_ex = ex; },
                 {.timeout_msec = 0}); // only the peer going away can end this drain

    auto& session = client.session();
    session.write(std::string(8u << 20, 'x'));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    session.stop_async();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    /* closing with unread data in its receive buffer makes the peer send a reset */
    peer.socket.close();
    session.wait_until_stopped();

    REQUIRE(session.pending_bytes() != 0);
    REQUIRE(disconnect_ex != nullptr);
    REQUIRE(session.last_error() == disconnect_ex);
}

TEST_CASE("tcp_session: escalating a stalled drain with stop_async_force() stays clean",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("stop_async_force() did not end a stalled drain");

    std::exception_ptr disconnect_ex;
    deaf_peer peer(4462);
    tcp_client client;
    peer.connect(client, [&](tcp_session&, std::exception_ptr ex) { disconnect_ex = ex; },
                 {.timeout_msec = 0});

    auto& session = client.session();
    session.write(std::string(8u << 20, 'x'));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    session.stop_async();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    session.stop_async_force();
    session.wait_until_stopped();

    // the data is dropped on purpose, which is not an error
    REQUIRE(session.pending_bytes() != 0);
    REQUIRE(disconnect_ex == nullptr);
    REQUIRE(session.last_error() == nullptr);

    peer.socket.close();
}

TEST_CASE("tcp_session: a graceful stop that drains everything stays clean",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("a graceful stop never drained");

    constexpr size_t size = 4u << 20;
    std::atomic<size_t> received{0};

    tcp_server::CallBacks callbacks;
    callbacks.OnSessionDataAvailable = [&](tcp_server&, auto, const std::byte*, size_t n) {
        received += n;
    };
    tcp_server server;
    server.start({end_point("127.0.0.1", 4463)}, callbacks);

    std::exception_ptr disconnect_ex;
    tcp_client client;
    client.connect(end_point("127.0.0.1", 4463), nullptr,
                   [&](tcp_session&, std::exception_ptr ex) { disconnect_ex = ex; });

    auto& session = client.session();
    session.write(std::string(size, 'x'));
    session.stop_async();
    session.wait_until_stopped();

    REQUIRE(session.pending_bytes() == 0);
    REQUIRE(disconnect_ex == nullptr);
    REQUIRE(session.last_error() == nullptr);

    while (received < size)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

/* A raw peer on an OS-chosen port, for the half-close tests below. */
struct raw_peer {
    raw_peer() : acceptor(ctx, {boost::asio::ip::make_address("127.0.0.1"), 0}) {}

    [[nodiscard]] end_point endpoint() const {
        return end_point("127.0.0.1", acceptor.local_endpoint().port());
    }

    /* Reads until the stream ends; returns what arrived */
    std::string read_to_end() {
        std::string out;
        std::array<char, 65536> buf;
        boost::system::error_code ec;
        for (;;) {
            const auto n = socket.read_some(boost::asio::buffer(buf), ec);
            if (ec)
                return out;
            out.append(buf.data(), n);
        }
    }

    boost::asio::io_context ctx;
    boost::asio::ip::tcp::acceptor acceptor;
    boost::asio::ip::tcp::socket socket{ctx};
};

TEST_CASE("tcp_session: the peer finishing sending mid-drain does not cut the drain short",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("a drain to a half-closed peer did not finish");

    constexpr size_t size = 8u << 20;
    raw_peer peer;
    peer.acceptor.set_option(boost::asio::socket_base::receive_buffer_size(4096));

    std::atomic<bool> stop_requested{false};
    std::string received;
    std::jthread peer_thread([&] {
        peer.acceptor.accept(peer.socket);
        while (!stop_requested)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(100)); // the drain is stalled on us

        /* finished sending, but still reading */
        peer.socket.shutdown(boost::asio::socket_base::shutdown_send);
        received = peer.read_to_end();
    });

    std::exception_ptr disconnect_ex;
    tcp_client client;
    client.connect(peer.endpoint(), nullptr,
                   [&](tcp_session&, std::exception_ptr ex) { disconnect_ex = ex; },
                   nullptr, {.timeout_msec = 0, .send_buffer_size = 4096});

    auto& session = client.session();
    session.write(std::string(size, 'x'));
    session.stop_async(); // no onPeerFinishedSending: this must hold without opting in
    stop_requested = true;
    session.wait_until_stopped();
    peer_thread.join();

    REQUIRE(received.size() == size);
    REQUIRE(session.pending_bytes() == 0);
    REQUIRE(disconnect_ex == nullptr);
}

TEST_CASE("tcp_session: with onPeerFinishedSending, the session stays up to reply",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("a half-closed session never replied");

    raw_peer peer;
    std::string peer_received;
    std::jthread peer_thread([&] {
        peer.acceptor.accept(peer.socket);
        boost::asio::write(peer.socket, boost::asio::buffer(std::string("request")));
        peer.socket.shutdown(boost::asio::socket_base::shutdown_send);
        peer_received = peer.read_to_end();
    });

    std::string data;
    std::string data_at_finish;
    std::atomic<int> finished{0};
    std::atomic<bool> connected_at_finish{false};
    std::exception_ptr disconnect_ex;
    std::atomic<bool> disconnected{false};

    tcp_client client;
    client.connect(
        peer.endpoint(),
        [&](tcp_session&, const std::byte* d, size_t n) {
            data.append(reinterpret_cast<const char*>(d), n);
        },
        [&](tcp_session&, std::exception_ptr ex) {
            disconnect_ex = ex;
            disconnected = true;
        },
        [&](tcp_session& s) {
            ++finished;
            data_at_finish = data;              // every byte was reported before this
            connected_at_finish = s.is_connected();
            s.write("reply");                   // still writable
            s.stop_async();                     // drains the reply, then ends cleanly
        },
        {});

    peer_thread.join();
    while (!disconnected)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    REQUIRE(finished == 1);
    REQUIRE(data_at_finish == "request");
    REQUIRE(connected_at_finish);
    REQUIRE(peer_received == "reply");
    REQUIRE(disconnect_ex == nullptr);
}

TEST_CASE("tcp_session: without onPeerFinishedSending, the peer finishing ends the session",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("a half-closed session without the callback never ended");

    raw_peer peer;
    std::jthread peer_thread([&] {
        peer.acceptor.accept(peer.socket);
        peer.socket.shutdown(boost::asio::socket_base::shutdown_send);
        peer.read_to_end();
    });

    std::exception_ptr disconnect_ex;
    std::atomic<bool> disconnected{false};
    tcp_client client;
    client.connect(peer.endpoint(), nullptr, [&](tcp_session&, std::exception_ptr ex) {
        disconnect_ex = ex;
        disconnected = true;
    });

    while (!disconnected)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    // unchanged behaviour: the end of file is the reason
    REQUIRE(disconnect_ex != nullptr);
    REQUIRE_THROWS_AS(std::rethrow_exception(disconnect_ex), sg::exceptions::net::connection_closed);
}

TEST_CASE("tcp_session: a half-closed session notices a peer that has gone when it writes",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("writing to a vanished peer never failed");

    raw_peer peer;
    std::jthread peer_thread([&] {
        peer.acceptor.accept(peer.socket);
        peer.socket.close(); // gone altogether, not just finished sending
    });

    std::exception_ptr disconnect_ex;
    std::atomic<bool> disconnected{false};
    std::atomic<bool> finished{false};
    tcp_client client;
    client.connect(
        peer.endpoint(), nullptr,
        [&](tcp_session&, std::exception_ptr ex) {
            disconnect_ex = ex;
            disconnected = true;
        }, [&](tcp_session&) { finished = true; },
        {});

    while (!finished)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    /* The first write can still be taken by the kernel; the peer answers it with a reset, and a
     * later one fails */
    auto& session = client.session();
    while (!disconnected) {
        try {
            session.write("hello");
        } catch (const std::runtime_error&) {
            // the session went down between the check and the write
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    REQUIRE(disconnect_ex != nullptr);
}

TEST_CASE("tcp_session: a throwing onPeerFinishedSending ends the session with its exception",
          "[sg::net::tcp_session]") {
    scoped_deadline watchdog("a throwing onPeerFinishedSending never ended the session");

    raw_peer peer;
    std::jthread peer_thread([&] {
        peer.acceptor.accept(peer.socket);
        peer.socket.shutdown(boost::asio::socket_base::shutdown_send);
        peer.read_to_end();
    });

    std::exception_ptr disconnect_ex;
    std::atomic<bool> disconnected{false};
    tcp_client client;
    client.connect(
        peer.endpoint(), nullptr,
        [&](tcp_session&, std::exception_ptr ex) {
            disconnect_ex = ex;
            disconnected = true;
        }, [](tcp_session&) { throw std::logic_error("boom"); },
        {});

    while (!disconnected)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    REQUIRE_THROWS_AS(std::rethrow_exception(disconnect_ex), std::logic_error);
}

TEST_CASE("tcp_session: onPeerFinishedSending is not called while a graceful stop drains",
          "[sg::net::tcp_session]") {
    /* The callback's usual "write the reply" cannot work once a stop is under way, and used to cut
     * the drain short when it threw */
    scoped_deadline watchdog("a drain to a half-closed peer, with the callback set, did not finish");

    constexpr size_t size = 8u << 20;
    raw_peer peer;
    peer.acceptor.set_option(boost::asio::socket_base::receive_buffer_size(4096));

    std::atomic<bool> stop_requested{false};
    std::string received;
    std::jthread peer_thread([&] {
        peer.acceptor.accept(peer.socket);
        while (!stop_requested)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(100)); // the drain is stalled on us
        peer.socket.shutdown(boost::asio::socket_base::shutdown_send);
        received = peer.read_to_end();
    });

    std::exception_ptr disconnect_ex;
    std::atomic<int> finished{0};
    tcp_client client;
    client.connect(
        peer.endpoint(), nullptr, [&](tcp_session&, std::exception_ptr ex) { disconnect_ex = ex; },
        [&](tcp_session& s) {
            ++finished;
            s.write("reply");
            s.stop_async();
        },
        {.timeout_msec = 0, .send_buffer_size = 4096});

    auto& session = client.session();
    session.write(std::string(size, 'x'));
    session.stop_async();
    stop_requested = true;
    session.wait_until_stopped();
    peer_thread.join();

    REQUIRE(finished == 0);
    REQUIRE(received.size() == size);
    REQUIRE(disconnect_ex == nullptr);
}

TEST_CASE("tcp_session: a half-closed session keeps itself alive until it ends",
          "[sg::net::tcp_session]") {
    /* Nothing but its own coroutines holds this session, as a fire-and-forget caller would leave
     * it. Once the peer finishes sending there is no reader left to hold it, and it used to be
     * destroyed while still running. */
    scoped_deadline watchdog("an unowned half-closed session did not end");

    boost::asio::io_context ctx;
    auto work = boost::asio::make_work_guard(ctx);
    std::jthread io([&] { ctx.run(); });

    /* released on the way out even if a REQUIRE fails, so that `io` can be joined */
    struct release_work {
        decltype(work)& guard;
        ~release_work() { guard.reset(); }
    } release{work};

    boost::asio::ip::tcp::acceptor acceptor(ctx, {boost::asio::ip::make_address("127.0.0.1"), 0});
    boost::asio::ip::tcp::socket peer(ctx);
    peer.connect(acceptor.local_endpoint());

    std::atomic<tcp_session*> half_closed{nullptr};
    std::weak_ptr<tcp_session> watch; // set on the strand, before half_closed is published
    std::atomic<bool> disconnected{false};
    std::exception_ptr disconnect_ex;
    {
        auto session = make_tcp_session(
            ctx, acceptor.accept(), {},
            tcp_session::Callbacks{
                .onDisconnected =
                    [&](tcp_session&, std::exception_ptr ex) {
                        disconnect_ex = ex;
                        disconnected = true;
                    },
                .onPeerFinishedSending =
                    [&](tcp_session& s) {
                        watch = s.weak_from_this();
                        half_closed = &s;
                    }},
            {});
        session->start();
    } // our reference goes: only the session's own coroutines hold it now

    peer.shutdown(boost::asio::socket_base::shutdown_send);
    while (!half_closed)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // still alive and up, and usable: reply, then end it
    tcp_session* session = half_closed;
    REQUIRE(session->is_connected());
    session->write("reply");
    session->stop_async();

    std::string received;
    std::array<char, 64> buf;
    boost::system::error_code ec;
    for (;;) {
        const auto n = peer.read_some(boost::asio::buffer(buf), ec);
        if (ec)
            break;
        received.append(buf.data(), n);
    }

    while (!disconnected)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    REQUIRE(received == "reply");
    REQUIRE(disconnect_ex == nullptr);

    /* and once it has ended, it lets itself go: nothing else held it */
    while (!watch.expired())
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

TEST_CASE("tcp_session: a stop landing during onPeerFinishedSending does not cut its drain short",
          "[sg::net::tcp_session]") {
    /* hide trace message */
    scoped_trace trace(sg::debug::exception_trace_mode::none);

    /* The callback is running when another thread asks for a graceful stop with data still
     * queued. The reply the callback then writes is refused (a throw), and that must not turn the
     * stop into a forced one. */
    scoped_deadline watchdog("a stop racing onPeerFinishedSending did not finish");

    constexpr size_t size = 8u << 20;
    raw_peer peer;
    peer.acceptor.set_option(boost::asio::socket_base::receive_buffer_size(4096));

    /* one-way flags, each set once and waited on by any number of threads */
    std::atomic<bool> in_callback{false};
    std::atomic<bool> stop_done{false};
    auto wait_for = [](std::atomic<bool>& flag) {
        while (!flag.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    };
    std::atomic<bool> write_refused{false};
    std::exception_ptr disconnect_ex;

    tcp_client client;
    std::string received;
    std::jthread peer_thread([&] {
        peer.acceptor.accept(peer.socket);
        std::this_thread::sleep_for(std::chrono::milliseconds(100)); // the write is stalled on us
        peer.socket.shutdown(boost::asio::socket_base::shutdown_send);
        wait_for(in_callback); // the session is inside onPeerFinishedSending...
        wait_for(stop_done);   // ...and a stop has been asked for: now drain
        received = peer.read_to_end();
    });

    client.connect(
        peer.endpoint(), nullptr, [&](tcp_session&, std::exception_ptr ex) { disconnect_ex = ex; },
        [&](tcp_session& s) {
            in_callback = true;
            wait_for(stop_done); // wait for the other thread's stop_async()
            try {
                s.write("reply");
            } catch (const std::runtime_error&) {
                write_refused = true;
                throw; // let it escape, as a callback that does not expect it would
            }
        },
        {.timeout_msec = 0, .send_buffer_size = 4096});

    auto& session = client.session();
    session.write(std::string(size, 'x'));

    wait_for(in_callback);
    session.stop_async(); // the writer is busy, so this drains: stop_requested
    const auto state_after_stop = session.state();
    stop_done = true; // released before the REQUIRE, so a failure cannot leave the callback waiting
    REQUIRE(state_after_stop == tcp_session::state_t::stop_requested);

    session.wait_until_stopped();
    peer_thread.join();

    REQUIRE(write_refused);
    REQUIRE(received.size() == size); // the drain was not cut short
    REQUIRE(disconnect_ex == nullptr);
}
