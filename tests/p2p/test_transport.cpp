// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "network_simulator.h"

using namespace solidvnc;
using namespace solidvnc::p2p;
using namespace std::chrono_literals;

namespace {

using Bytes = std::vector<std::uint8_t>;

/**
 * Make data that does not repeat.
 * @param size  The number of bytes.
 * @param seed  Selects the data.
 */
Bytes makeData(std::size_t size, unsigned seed) {
    std::mt19937 random(seed);
    Bytes data(size);
    for (std::uint8_t& byte : data) byte = static_cast<std::uint8_t>(random());
    return data;
}

/** One direction of a transfer. */
struct Transfer {
    Transport& from;
    Transport& to;
    Bytes data;
    std::size_t sent = 0;
    Bytes received{};

    /** Write and read what is possible. */
    void step() {
        sent += from.write(std::span(data).subspan(sent));
        if (sent == data.size()) from.finish();
        for (Bytes part(10000); to.readable();) {
            part.resize(to.read(part));
            received.insert(received.end(), part.begin(), part.end());
        }
    }

    bool complete() const { return to.ended() && from.delivered(); }
};

/**
 * Send data in the two directions.
 * @param link  The network.
 * @param size  The number of bytes.
 * @return The time. The test fails if the data is not correct.
 */
double transfer(const test::LinkOptions& link, std::size_t size) {
    std::vector<test::Connection> connections;
    connections.push_back(test::connectSides());
    Transport& client = *connections[0].client;
    Transport& server = *connections[0].server;
    test::Link up(link, 1), down(link, 2);
    Transfer first{client, server, makeData(size / 10, 1)}, second{server, client, makeData(size, 2)};
    const Time start{1h};
    Time now = start;
    test::simulate(connections, up, down, now, [&](Time time) {
        first.step();
        second.step();
        return !(first.complete() && second.complete()) && time < start + 1h;
    });
    CHECK(first.complete());
    CHECK(second.complete());
    CHECK((first.received == first.data));
    CHECK((second.received == second.data));
    return std::chrono::duration<double>(now - start).count();
}

constexpr Token kOwn{1}, kOther{2};

}  // namespace

TEST_CASE("The transport delivers all data in bad networks") {
    test::LinkOptions link;
    SUBCASE("a good network") {}
    SUBCASE("many lost packets") { link.loss = 0.2; }
    SUBCASE("half of the packets are lost") { link.loss = 0.5; }
    SUBCASE("an incorrect sequence") { link.jitter = 40ms; }
    SUBCASE("a small buffer") { link.buffer = 5000; }
    SUBCASE("a slow modem") {
        link.rate = 4000;
        link.delay = 300ms;
    }
    CHECK(transfer(link, link.rate < 10000 ? 50'000 : 1'000'000) > 0);
}

TEST_CASE("The transport uses most of the speed of the network") {
    test::LinkOptions link{5e6, 40ms, 500'000};
    const double ideal = 20e6 / link.rate;
    SUBCASE("without loss") { CHECK(transfer(link, 20'000'000) < ideal * 1.3); }
    SUBCASE("with some loss") {
        link.loss = 0.02;
        CHECK(transfer(link, 20'000'000) < ideal * 1.4);
    }
}

TEST_CASE("The sender stops while the receiver does not read") {
    std::vector<test::Connection> connections;
    connections.push_back(test::connectSides());
    Transport& client = *connections[0].client;
    Transport& server = *connections[0].server;
    test::Link up({1e7, 5ms, 1'000'000}, 1), down({1e7, 5ms, 1'000'000}, 2);
    const Bytes data = makeData(3 * Transport::kBuffer, 3);
    std::size_t sent = 0;
    Time now{1h};
    const Time pause = now + 30s;
    Bytes received, part(50'000);
    test::simulate(connections, up, down, now, [&](Time time) {
        sent += server.write(std::span(data).subspan(sent));
        if (time < pause) return true;
        // The sender must find out that there is space again.
        const std::size_t size = client.read(part);
        received.insert(received.end(), part.begin(), part.begin() + static_cast<std::ptrdiff_t>(size));
        return received.size() < data.size() && time < pause + 60s;
    });
    CHECK((received == data));
}

TEST_CASE("The transport ignores packets that are not correct") {
    Transport transport(kOwn, kOther), peer(kOther, kOwn);
    const Time now{1h};
    peer.write(Bytes(100, 7));
    Bytes packet;
    REQUIRE(peer.nextPacket(packet, now));
    for (std::size_t i = 0; i < 9; ++i) {
        Bytes changed = packet;
        changed[i] ^= 0x40;
        CHECK_FALSE(transport.receive(changed, now));
        CHECK_FALSE(transport.receive(std::span(packet).first(i), now));
    }
    CHECK_FALSE(transport.readable());

    // An answer to a packet that does not exist.
    Bytes answer{0x84};
    answer.insert(answer.end(), kOwn.begin(), kOwn.end());
    answer.insert(answer.end(), {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 9});
    CHECK_FALSE(transport.receive(answer, now));

    CHECK(transport.receive(packet, now));
    CHECK(transport.receive(packet, now));  // The same packet again adds no data.
    Bytes out(1000);
    CHECK(transport.read(out) == 100);
    CHECK_FALSE(transport.readable());
}

TEST_CASE("The queue of bytes keeps the sequence while its memory grows") {
    ByteQueue queue;
    const Bytes data = makeData(100'000, 4);
    std::size_t in = 0, out = 0;
    std::mt19937 random(5);
    while (out < data.size()) {
        const std::size_t add = std::min<std::size_t>(random() % 7000, data.size() - in);
        queue.append(std::span(data).subspan(in, add));
        in += add;
        Bytes part(random() % (queue.size() + 1));
        queue.copy(0, part);
        queue.drop(part.size());
        REQUIRE(std::equal(part.begin(), part.end(), data.begin() + static_cast<std::ptrdiff_t>(out)));
        out += part.size();
    }
    CHECK(queue.empty());
}
