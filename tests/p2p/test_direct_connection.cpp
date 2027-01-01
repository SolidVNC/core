// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <future>
#include <numeric>
#include <thread>

#include "solidvnc/base/error.h"
#include "solidvnc/p2p/direct_connection.h"

using namespace solidvnc;
using namespace solidvnc::p2p;
using namespace std::chrono_literals;

namespace {

using Bytes = std::vector<std::uint8_t>;

/** The two sides in this process, with real sockets. */
struct Pair {
    DirectConnection client;
    DirectConnection server;

    /**
     * Connect the two sides.
     * @param options  The settings.
     */
    explicit Pair(const DirectOptions& options = {}) : client(DirectRole::Client, options), server(DirectRole::Server, options) {
        const std::string first = client.offer(), second = server.offer();
        auto other = std::async(std::launch::async, [&] { server.connect(first); });
        client.connect(second);
        other.get();
    }
};

/**
 * Read an exact number of bytes.
 * @param in    The source.
 * @param size  The number.
 */
Bytes readAll(InputStream& in, std::size_t size) {
    Bytes data(size);
    for (std::size_t at = 0; at < size;) {
        const std::size_t got = in.readSome(std::span(data).subspan(at));
        if (got == 0) break;
        at += got;
    }
    return data;
}

}  // namespace

TEST_CASE("Two sides connect with real sockets and send data") {
    Pair pair;
#ifndef macintosh  // The simulator of this system has no address in a local network.
    CHECK(pair.client.path() == DirectPath::Local);
#endif
    Bytes data(5'000'000);
    std::iota(data.begin(), data.end(), std::uint8_t{0});
    std::thread writer([&] { pair.server.write(data); });
    const Bytes received = readAll(pair.client, data.size());
    writer.join();
    CHECK((received == data));

    pair.client.write(Bytes{1, 2, 3});
    CHECK(readAll(pair.server, 3) == Bytes{1, 2, 3});
}

TEST_CASE("The other side gets the last data and then the end") {
    Pair pair;
    Bytes data(300'000, 9);
    pair.server.write(data);
    pair.server.shutdown();
    CHECK((readAll(pair.client, data.size()) == data));
    Bytes more(10);
    CHECK(pair.client.readSome(more) == 0);
    CHECK_THROWS_AS(pair.server.write(data), NetworkError);
}

TEST_CASE("shutdown() stops a read and the search for a path") {
    SUBCASE("a read") {
        Pair pair;
        std::thread stopper([&] {
            std::this_thread::sleep_for(50ms);
            pair.client.shutdown();
        });
        Bytes out(10);
        CHECK(pair.client.readSome(out) == 0);
        stopper.join();
    }
    SUBCASE("the search") {
        DirectConnection client(DirectRole::Client, {}), server(DirectRole::Server, {});
        static_cast<void>(client.offer());
        std::thread stopper([&] {
            std::this_thread::sleep_for(50ms);
            client.shutdown();
        });
        CHECK_THROWS_AS(client.connect(server.offer()), NetworkError);
        stopper.join();
    }
}

TEST_CASE("The search for a path ends after the timeout") {
    DirectOptions options;
    options.timeout = 1s;
    DirectConnection client(DirectRole::Client, options);
    static_cast<void>(client.offer());
    CHECK_THROWS_AS(client.connect("incorrect"), ProtocolError);
    std::string other;
    {
        DirectConnection server(DirectRole::Server, options);
        other = server.offer();
    }
    CHECK_THROWS_AS(client.connect(other), NetworkError);
}
