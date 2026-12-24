#include "helpers.h"

#include <atomic>
#include <chrono>
#include <semaphore>
#include <thread>
#include <type_traits>
#include <utility>
#include <catch2/catch_test_macros.hpp>
#include <boost/asio.hpp>
#include <sg/net/tcp_client_sync.h>
#include <sg/net/tcp_server.h>

using namespace sg::net;

/* ~tcp_client_sync() calls disconnect(), and a destructor is implicitly noexcept, so anything
 * escaping disconnect() would be std::terminate. Asserted here rather than left to review */
static_assert(noexcept(std::declval<tcp_client_sync&>().disconnect()),
              "tcp_client_sync::disconnect() must be noexcept: the destructor calls it");
static_assert(std::is_nothrow_destructible_v<tcp_client_sync>,
              "~tcp_client_sync() must not be able to throw");

// port 55555 can't be used on macOS!
static end_point ep("127.0.0.1", 4444);

TEST_CASE("tcp_client_sync: unused client can be destructed", "[sg::net::tcp_client_sync]") {
    tcp_client_sync client;
}

TEST_CASE("tcp_client_sync: check destructor works after disconnect", "[sg::net::tcp_client_sync]") {
    tcp_client_sync client;
    {
        tcp_server server;
        server.start({ep}, tcp_server::CallBacks());
        client.connect(ep);
    }
}

TEST_CASE("tcp_client_sync: check connect/disconn", "[sg::net::tcp_client_sync]") {
    std::binary_semaphore connected{0};
    std::binary_semaphore disconn{0};

    tcp_server server;
    tcp_server::session_created_cb_t onConn= [&](tcp_server&, tcp_server::session_id_t) {
        connected.release();
    };

    tcp_server::session_disconnected_cb_t Disconn= [&](tcp_server&, tcp_server::session_id_t, std::exception_ptr) {
        disconn.release();
    };

    tcp_server::CallBacks cb;
    cb.OnSessionCreated = onConn;
    cb.OnDisconnected=Disconn;
    server.start({ep}, cb);

    tcp_client_sync client;

    // Check connection
    client.connect(ep);
    connected.acquire();

    //Check disconn
    client.disconnect();
    disconn.acquire();
}

TEST_CASE("tcp_client_sync: check disconnection on destructor", "[sg::net::tcp_client_sync]") {
    std::binary_semaphore disconn{0};

    tcp_server server;
    tcp_server::session_disconnected_cb_t Disconn = [&](tcp_server&, tcp_server::session_id_t,
                                                        std::exception_ptr) {
        disconn.release();
    };

    tcp_server::CallBacks cb;
    cb.OnDisconnected = Disconn;
    server.start({ep}, cb);

    {
        tcp_client_sync client;
        client.connect(ep);
    }
    disconn.acquire();
}

TEST_CASE("tcp_client_sync: check read_until()", "[sg::net::tcp_client_sync]") {
    tcp_server server;
    tcp_server::session_created_cb_t onConn= [&](tcp_server&, tcp_server::session_id_t id) {
        server.write(id, "\nHELLO1\nHELLO2\nHELLO3\n");
    };

    tcp_server::CallBacks cb;
    cb.OnSessionCreated = onConn;
    server.start({ep}, cb);

    tcp_client_sync client;
    client.connect(ep);
    REQUIRE(client.read_until("\n") == "\n");
    REQUIRE(client.read_until("\n") == "HELLO1\n");
    REQUIRE(client.read_until("\n") == "HELLO2\n");
    REQUIRE(client.read_until("\n") == "HELLO3\n");
}

TEST_CASE("tcp_client_sync: check read_until() keeps partial data on a timeout",
          "[sg::net::tcp_client_sync]") {
    tcp_server server;
    tcp_server::CallBacks cb;
    cb.OnSessionCreated = [&](tcp_server& s, tcp_server::session_id_t id) { s.write(id, "123"); };
    server.start({ep}, cb);

    tcp_client_sync client;
    client.connect(ep);
    client.set_timeout(500);

    /* the delimiter never arrives */
    REQUIRE_THROWS_AS(client.read_until("\n"), sg::exceptions::net::time_out);

    /* the bytes that did arrive must be buffered as-is, and the connection must still be usable */
    REQUIRE(client.is_connected());
    REQUIRE(client.read(3) == "123");
}

TEST_CASE("tcp_client_sync: check read_until() resumes correctly after a timeout",
          "[sg::net::tcp_client_sync]") {
    std::atomic<tcp_server::session_id_t> session_id{0};
    std::binary_semaphore connected{0};

    tcp_server server;
    tcp_server::CallBacks cb;
    cb.OnSessionCreated = [&](tcp_server& s, tcp_server::session_id_t id) {
        session_id = id;
        s.write(id, "12");
        connected.release();
    };
    server.start({ep}, cb);

    tcp_client_sync client;
    client.connect(ep);
    client.set_timeout(500);
    connected.acquire();

    /* only part of the line has been sent, so this must time out */
    REQUIRE_THROWS_AS(client.read_until("\n"), sg::exceptions::net::time_out);

    /* once the rest of the line arrives the whole line must be returned: a timed out read must
     * not consume, or misalign, what it already buffered */
    server.write(session_id, "34\n");
    REQUIRE(client.read_until("\n") == "1234\n");
}

TEST_CASE("tcp_client_sync: check read_some()", "[sg::net::tcp_client_sync]") {
    tcp_server server;
    tcp_server::session_created_cb_t onConn= [&](tcp_server&, tcp_server::session_id_t id) {
        server.write(id, "1234567890");
    };

    tcp_server::CallBacks cb;
    cb.OnSessionCreated = onConn;
    server.start({ep}, cb);

    tcp_client_sync client;
    client.connect(ep);

    // throw error if this takes longer than 1 second
    scoped_deadline timeout("read_some failed", std::chrono::seconds(1));

    std::string result;
    while (true) {
        result += client.read_some();
        if (result == "1234567890")
            break;
    };
}

TEST_CASE("tcp_client_sync: check read_some() returns short reads", "[sg::net::tcp_client_sync]") {
    tcp_server server;
    tcp_server::CallBacks cb;
    cb.OnSessionCreated = [&](tcp_server& s, tcp_server::session_id_t id) { s.write(id, "123"); };
    server.start({ep}, cb);

    tcp_client_sync client;
    client.connect(ep);
    client.set_timeout(500);

    /* only 3 bytes are ever sent, read_some() must return those rather than wait for 10 */
    REQUIRE(client.read_some() == "123");
}

TEST_CASE("tcp_client_sync: check read()", "[sg::net::tcp_client_sync]") {
    tcp_server server;
    tcp_server::CallBacks cb;
    cb.OnSessionCreated = [&](tcp_server& s, tcp_server::session_id_t id) {
        s.write(id, "\n1234567890");
    };
    server.start({ep}, cb);

    tcp_client_sync client;
    client.connect(ep);
    REQUIRE(client.read_until("\n") == "\n");
    REQUIRE(client.read(1) == "1");
    REQUIRE(client.read(2) == "23");
    REQUIRE(client.read(3) == "456");
    REQUIRE(client.read(4) == "7890");
}

TEST_CASE("tcp_client_sync: check read() times out on a short read", "[sg::net::tcp_client_sync]") {
    tcp_server server;
    tcp_server::CallBacks cb;
    cb.OnSessionCreated = [&](tcp_server& s, tcp_server::session_id_t id) { s.write(id, "123"); };
    server.start({ep}, cb);

    tcp_client_sync client;
    client.connect(ep);
    client.set_timeout(500);

    /* only 3 of the 10 bytes are ever sent */
    REQUIRE_THROWS_AS(client.read(10), sg::exceptions::net::time_out);

    /* the bytes that did arrive must be buffered, and the connection must still be usable */
    REQUIRE(client.is_connected());
    REQUIRE(client.read(3) == "123");
}

TEST_CASE("tcp_client_sync: check write()", "[sg::net::tcp_client_sync]") {
    tcp_server server;
    tcp_server::session_data_available_cb_t onData = [&](tcp_server&, tcp_server::session_id_t id,
                                                         const std::byte* data, size_t size) {
        server.write(id, data, size);
    };

    tcp_server::CallBacks cb;
    cb.OnSessionDataAvailable = onData;
    server.start({ep}, cb);

    tcp_client_sync client;
    client.connect(ep);
    client.write("1234567890\n");
    REQUIRE(client.read_until("\n")=="1234567890\n");
}

TEST_CASE("tcp_client_sync: buffered data does not survive a reconnect",
          "[sg::net::tcp_client_sync]") {
    std::atomic_int connections{0};

    tcp_server server;
    tcp_server::CallBacks cb;
    cb.OnSessionCreated = [&](tcp_server& s, tcp_server::session_id_t id) {
        if (++connections == 1)
            s.write(id, "a\r\nSTALE\r\n");
        else
            s.write(id, "FRESH\r\n");
    };
    server.start({ep}, cb);

    tcp_client_sync client;

    /* leaves "STALE\r\n" buffered in the client */
    client.connect(ep);
    REQUIRE(client.read_until("\r\n") == "a\r\n");
    client.disconnect();

    client.connect(ep);
    REQUIRE(client.read_until("\r\n") == "FRESH\r\n");
}

TEST_CASE("tcp_client_sync: buffered data does not survive a reconnect, read_some()",
          "[sg::net::tcp_client_sync]") {
    std::atomic_int connections{0};

    tcp_server server;
    tcp_server::CallBacks cb;
    cb.OnSessionCreated = [&](tcp_server& s, tcp_server::session_id_t id) {
        if (++connections == 1)
            s.write(id, "a\r\nSTALE");
        else
            s.write(id, "FRESH");
    };
    server.start({ep}, cb);

    tcp_client_sync client;

    /* leaves "STALE" buffered in the client */
    client.connect(ep);
    REQUIRE(client.read_until("\r\n") == "a\r\n");
    client.disconnect();

    client.connect(ep);
    REQUIRE(client.read(5) == "FRESH");
}

TEST_CASE("tcp_client_sync: check reading when disconnected throws an error", "[sg::net::tcp_client_sync]") {
    tcp_client_sync client;
    REQUIRE_THROWS(client.read_until("\n"));
    REQUIRE_THROWS(client.read_some());
    REQUIRE_THROWS(client.read(10));
    REQUIRE_THROWS(client.write("ss"));
}

TEST_CASE("tcp_client_sync: check timeout()", "[sg::net::tcp_client_sync]") {
    tcp_server server;
    server.start({ep}, {});

    tcp_client_sync client;
    client.connect(ep);
    client.set_timeout(100);
    REQUIRE_THROWS(client.read_until("\n"));
}
TEST_CASE("tcp_client_sync: is_connected() goes false when the peer departs",
          "[sg::net::tcp_client_sync]") {
    /* The wrapped session runs its own reader, so a departed peer is noticed on its own: unlike a
     * pure pull client, is_connected() goes false without needing a read to observe the failure. */
    tcp_server server;
    server.start({ep}, {});

    tcp_client_sync client;
    client.connect(ep, {});
    REQUIRE(client.is_connected());

    /* connect() returns as soon as the handshake completes, which can be before the server has
     * accepted and registered the session -- disconnect_all() would then disconnect nothing. */
    for (int i = 0; i < 400 && server.clients_count() != 1; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE(server.clients_count() == 1);

    server.disconnect_all();

    /* the reader observes the EOF on its own, so is_connected() flips to false without a read */
    for (int i = 0; i < 400 && client.is_connected(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE_FALSE(client.is_connected());

    /* the reason the connection went, not net::time_out: the peer really went */
    REQUIRE_THROWS_AS(client.read_some(), sg::exceptions::net::connection_closed);
}

TEST_CASE("tcp_client_sync: a connection lost to a write timeout reads as errc::timed_out",
          "[sg::net::tcp_client_sync]") {
    scoped_deadline watchdog("a stalled write never timed out");

    /* A peer that never reads, with a small receive window, so a large write cannot complete */
    boost::asio::io_context ctx;
    boost::asio::ip::tcp::acceptor acceptor(ctx, {boost::asio::ip::make_address("127.0.0.1"), 0});
    acceptor.set_option(boost::asio::socket_base::receive_buffer_size(2048));
    boost::asio::ip::tcp::socket peer(ctx);

    tcp_client_sync client;
    {
        std::jthread accepting([&] { acceptor.accept(peer); });
        client.connect(end_point("127.0.0.1", acceptor.local_endpoint().port()),
                       {.timeout_msec = 300, .send_buffer_size = 4096});
    }

    /* the write times out, and that takes the connection down */
    client.write(std::string(8u << 20, 'x'));
    for (int i = 0; i < 400 && client.is_connected(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    REQUIRE_FALSE(client.is_connected());

    /* not net::time_out, which from a read would mean "nothing yet, try again" */
    try {
        (void)client.read_some();
        FAIL("read_some() on a lost connection returned");
    } catch (const sg::exceptions::net::time_out&) {
        FAIL("a lost connection was reported as a read timeout");
    } catch (const sg::exceptions::net::system_error& e) {
        REQUIRE(e.code() == std::errc::timed_out);
    }
}
