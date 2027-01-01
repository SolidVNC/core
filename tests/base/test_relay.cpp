// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <array>
#include <chrono>
#include <thread>

#include "pipe.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/relay.h"
#include "solidvnc/base/udp_socket.h"

using namespace solidvnc;

TEST_CASE("relay sends the data in the two directions and stops at the end") {
    auto [client, clientSide] = test::makePipe();
    auto [server, serverSide] = test::makePipe();
    std::thread joined([&] { relay(*clientSide, *serverSide); });
    std::array<std::uint8_t, 4> data{};
    client->write(std::array<std::uint8_t, 2>{1, 2});
    CHECK(server->readSome(data) == 2);
    CHECK(data[1] == 2);
    server->write(std::array<std::uint8_t, 1>{7});
    CHECK(client->readSome(data) == 1);
    CHECK(data[0] == 7);
    client.reset();
    joined.join();
    CHECK(server->readSome(data) == 0);
}

TEST_CASE("UdpSocket reports a computer that does not answer") {
    // Port 1 has no program on a usual computer. Some systems report this, others do not.
    UdpSocket socket({"127.0.0.1", 1});
    CHECK_THROWS_AS(
        [&] {
            socket.send(std::array<std::uint8_t, 1>{1});
            socket.receive(std::chrono::milliseconds(100));
        }(),
        Error);
}
