// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "solidvnc/base/error.h"
#include "solidvnc/base/tcp_stream.h"

#include <atomic>

#ifndef _WIN32
#include <array>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace solidvnc;

TEST_CASE("TcpStream reports a connection that is not possible") {
    // Port 1 has no server on a usual computer.
    CHECK_THROWS_AS(TcpStream::connect({"127.0.0.1", 1}, std::chrono::seconds(5)), NetworkError);
}

TEST_CASE("TcpStream::connect does not start after a stop") {
    const std::atomic<bool> stop{true};
    CHECK_THROWS_AS(TcpStream::connect({"127.0.0.1", 1}, std::chrono::seconds(5), &stop),
                    CancelledError);
}

#ifndef _WIN32
namespace {

/** A socket that accepts one connection on the local computer. */
class Listener {
public:
    Listener() : handle_(socket(AF_INET, SOCK_STREAM, 0)) {
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof address;
        REQUIRE(bind(handle_, reinterpret_cast<sockaddr*>(&address), length) == 0);
        REQUIRE(listen(handle_, 1) == 0);
        REQUIRE(getsockname(handle_, reinterpret_cast<sockaddr*>(&address), &length) == 0);
        port = ntohs(address.sin_port);
    }
    ~Listener() { close(handle_); }

    /** Accept the connection. */
    int acceptOne() const { return accept(handle_, nullptr, nullptr); }

    std::uint16_t port = 0;

private:
    int handle_;
};

}  // namespace

TEST_CASE("TcpStream sends, receives and sees the end") {
    const Listener listener;
    const auto stream = TcpStream::connect({"127.0.0.1", listener.port});
    const int server = listener.acceptOne();
    stream->write(std::array<std::uint8_t, 3>{1, 2, 3});
    std::array<std::uint8_t, 3> data{};
    REQUIRE(recv(server, data.data(), 3, MSG_WAITALL) == 3);
    CHECK(data[2] == 3);
    REQUIRE(send(server, data.data(), 2, 0) == 2);
    close(server);
    CHECK(stream->readSome(data) == 2);
    CHECK(stream->readSome(data) == 0);
}

TEST_CASE("TcpStream::shutdown stops a read in a different thread") {
    const Listener listener;
    const auto stream = TcpStream::connect({"127.0.0.1", listener.port});
    const int server = listener.acceptOne();
    std::size_t got = 99;
    std::thread reader([&] {
        std::array<std::uint8_t, 1> data{};
        got = stream->readSome(data);
    });
    stream->shutdown();
    reader.join();
    CHECK(got == 0);
    close(server);
}

#ifdef __linux__
TEST_CASE("TcpStream::connect stops while a computer does not answer") {
    // Linux ignores new connections when the queue of a server is full.
    const Listener listener;
    std::vector<std::unique_ptr<TcpStream>> queue;
    const auto fill = [&] {
        for (int i = 0; i < 8; ++i) {
            queue.push_back(TcpStream::connect({"127.0.0.1", listener.port},
                                               std::chrono::milliseconds(200)));
        }
    };
    REQUIRE_THROWS_AS(fill(), NetworkError);

    std::atomic<bool> stop{false};
    std::thread user([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        stop = true;
    });
    const auto start = std::chrono::steady_clock::now();
    CHECK_THROWS_AS(
        TcpStream::connect({"127.0.0.1", listener.port}, std::chrono::seconds(30), &stop),
        CancelledError);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
    user.join();
}
#endif
#endif
