// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>

#include "solidvnc/base/error.h"
#include "solidvnc/base/wake.h"

using namespace solidvnc;

TEST_CASE("The text of a network card") {
    const NetworkCard card{{0x00, 0x1A, 0x2B, 0x3C, 0x4D, 0xFE}, {192, 168, 1, 255}};
    CHECK(formatNetworkCard(card) == "00-1A-2B-3C-4D-FE 192.168.1.255");
    CHECK(parseNetworkCard(formatNetworkCard(card)) == card);
    CHECK(parseNetworkCard("00:1a:2b:3c:4d:fe") == NetworkCard{card.address, {255, 255, 255, 255}});
    for (const char* text : {"", "00", "00-1A-2B-3C-4D", "00-1A-2B-3C-4D-F", "00-1A-2B-3C-4D-FE-00", "00-1A:2B-3C-4D-FE",
                             "00-1A-2B-3C-4D-GG", "00-1A-2B-3C-4D-FE ", "00-1A-2B-3C-4D-FE 1.2.3", "00-1A-2B-3C-4D-FE 1.2.3.256",
                             "00-1A-2B-3C-4D-FE 1.2.3.4 ", "-0-1A-2B-3C-4D-FE"}) {
        CAPTURE(text);
        CHECK_FALSE(parseNetworkCard(text));
    }
}

TEST_CASE("The packet that starts a computer") {
    const auto packet = makeWakePacket({1, 2, 3, 4, 5, 6});
    CHECK(std::ranges::all_of(packet.begin(), packet.begin() + 6, [](std::uint8_t value) { return value == 0xFF; }));
    for (std::size_t i = 6; i < packet.size(); ++i) CHECK(packet[i] == (i - 6) % 6 + 1);
}

TEST_CASE("Without a card, no packet goes out") { CHECK_THROWS_AS(wakeComputer({}), NetworkError); }

TEST_CASE("A packet goes out to all networks") {
    // The address is for local use only, and no real card has it.
    const NetworkCard card{{2, 0, 0, 0, 0, 1}, {127, 255, 255, 255}};
    CHECK_NOTHROW(wakeComputer({&card, 1}));
}
