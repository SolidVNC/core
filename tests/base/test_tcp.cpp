// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <thread>
#include <vector>

#include "solidvnc/base/error.h"
#include "solidvnc/base/tcp_listener.h"
#include "solidvnc/base/tcp_stream.h"

using namespace solidvnc;

namespace {

/** The two ends of a TCP connection on the local computer. */
struct Pair {
    TcpListener listener{{"127.0.0.1", 0}};
    std::unique_ptr<TcpStream> client = TcpStream::connect({"127.0.0.1", listener.port()});
    std::unique_ptr<TcpStream> server = listener.accept();
};

}  // namespace

TEST_CASE("TcpStream reports a connection that is not possible") {
    // Port 1 has no server on a usual computer.
    CHECK_THROWS_AS(TcpStream::connect({"127.0.0.1", 1}, std::chrono::seconds(5)), NetworkError);
}

TEST_CASE("TcpStream::connect does not start after a stop") {
    const std::atomic<bool> stop{true};
    CHECK_THROWS_AS(TcpStream::connect({"127.0.0.1", 1}, std::chrono::seconds(5), &stop),
                    CancelledError);
}

TEST_CASE("TcpStream sends, receives and sees the end") {
    Pair pair;
    pair.client->write(std::array<std::uint8_t, 3>{1, 2, 3});
    std::array<std::uint8_t, 8> data{};
    REQUIRE(pair.server->readSome(data) == 3);
    CHECK(data[2] == 3);
    pair.server->write(std::span(data).first(2));
    pair.server.reset();
    CHECK(pair.client->readSome(data) == 2);
    CHECK(pair.client->readSome(data) == 0);
}

TEST_CASE("TcpStream::shutdown stops a read in a different thread") {
    Pair pair;
    auto waiting = std::async(std::launch::async, [&] {
        std::array<std::uint8_t, 1> data{};
        return pair.client->readSome(data);
    });
    // The read must wait before the shutdown. The other side stays open.
    CHECK(waiting.wait_for(std::chrono::milliseconds(200)) == std::future_status::timeout);
    pair.client->shutdown();
    CHECK(waiting.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    pair.server.reset();  // A failure of the test must not stop the program.
    CHECK(waiting.get() == 0);
}

TEST_CASE("TcpStream::shutdown stops a write in a different thread") {
    Pair pair;
    auto waiting = std::async(std::launch::async, [&] {
        // The other side does not read, thus the buffers of the system become full.
        const std::vector<std::uint8_t> data(64 * 1024);
        for (;;) pair.client->write(data);
    });
    CHECK(waiting.wait_for(std::chrono::seconds(1)) == std::future_status::timeout);
    pair.client->shutdown();
    CHECK(waiting.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    pair.server.reset();
    CHECK_THROWS_AS(waiting.get(), NetworkError);
}

TEST_CASE("TcpStream sends many small parts to a slow reader") {
    Pair pair;
    constexpr std::size_t kParts = 5000;
    auto sender = std::async(std::launch::async, [&] {
        const std::array<std::uint8_t, 50> part{};
        for (std::size_t i = 0; i < kParts; ++i) pair.client->write(part);
        pair.client.reset();
    });
    std::array<std::uint8_t, 1000> data{};
    std::size_t total = 0;
    while (const std::size_t count = pair.server->readSome(data)) total += count;
    CHECK(total == kParts * 50);
    sender.get();
}

TEST_CASE("TcpListener gives the address of the client") {
    Pair pair;
    CHECK(pair.server->remote().host == "127.0.0.1");
    CHECK(pair.server->remote().port != 0);
    CHECK(pair.client->remote() == Endpoint{"127.0.0.1", pair.listener.port()});
}

TEST_CASE("TcpListener uses IPv4 and IPv6 if the system has them") {
    TcpListener listener({"", 0});
    REQUIRE(listener.port() != 0);
    const auto first = TcpStream::connect({"127.0.0.1", listener.port()});
    CHECK(listener.accept()->remote().host == "127.0.0.1");
    std::unique_ptr<TcpStream> second;
    try {
        second = TcpStream::connect({"::1", listener.port()}, std::chrono::seconds(5));
    } catch (const NetworkError&) {
        MESSAGE("This system has no IPv6.");
        return;
    }
    CHECK(listener.accept()->remote().host == "::1");
}

TEST_CASE("TcpListener finds a port that is free for IPv4 and IPv6") {
    try {
        const TcpListener listener({"::1", 0});
    } catch (const NetworkError&) {
        // Each free port is good, and old systems cannot open many sockets.
        MESSAGE("This system has no IPv6.");
        return;
    }
    // Use many ports with IPv4 only. Then some of the free IPv6 ports are not free for IPv4.
    std::vector<std::unique_ptr<TcpListener>> others;
    for (int i = 0; i < 100; ++i) others.push_back(std::make_unique<TcpListener>(Endpoint{"127.0.0.1", 0}));
    for (int i = 0; i < 1000; ++i) CHECK(TcpListener({"", 0}).port() != 0);
}

TEST_CASE("TcpListener refuses a port that is in use") {
    const TcpListener listener({"127.0.0.1", 0});
    CHECK_THROWS_AS(TcpListener({"127.0.0.1", listener.port()}), NetworkError);
}

TEST_CASE("TcpListener::stop ends a wait") {
    TcpListener listener({"127.0.0.1", 0});
    auto waiting = std::async(std::launch::async, [&] { return listener.accept(); });
    listener.stop();
    CHECK(waiting.get() == nullptr);
}

#ifdef __linux__
TEST_CASE("TcpStream::connect stops while a computer does not answer") {
    // Linux ignores new connections when the queue of a server is full.
    const TcpListener listener({"127.0.0.1", 0});
    const Endpoint address{"127.0.0.1", listener.port()};
    std::vector<std::unique_ptr<TcpStream>> queue;
    const auto fill = [&] {
        for (int i = 0; i < 512; ++i) {
            queue.push_back(TcpStream::connect(address, std::chrono::milliseconds(200)));
        }
    };
    REQUIRE_THROWS_AS(fill(), NetworkError);

    std::atomic<bool> stop{false};
    std::thread user([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        stop = true;
    });
    const auto start = std::chrono::steady_clock::now();
    CHECK_THROWS_AS(TcpStream::connect(address, std::chrono::seconds(30), &stop), CancelledError);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
    user.join();
}
#endif
