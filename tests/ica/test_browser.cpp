// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <string_view>

#include "solidvnc/base/error.h"
#include "solidvnc/ica/browser.h"

using namespace solidvnc;
using namespace solidvnc::ica;
using namespace std::string_view_literals;

namespace {

/**
 * Make an answer packet.
 * @param names  The names, with a zero byte after each one.
 * @param last   The value of the "last packet" byte.
 */
std::vector<std::uint8_t> makeAnswer(std::string_view names, bool last) {
    std::vector<std::uint8_t> packet(40);
    packet.insert(packet.end(), names.begin(), names.end());
    packet[0] = static_cast<std::uint8_t>(packet.size());
    packet[30] = last;
    return packet;
}

}  // namespace

TEST_CASE("parseBrowserAnswer reads the names") {
    const BrowserAnswer answer = parseBrowserAnswer(makeAnswer("Notepad\0Caf\xe9\0"sv, true));
    CHECK(answer.names == std::vector<std::string>{"Notepad", "Caf\xc3\xa9"});
    CHECK(answer.last);
    CHECK_FALSE(parseBrowserAnswer(makeAnswer("A\0"sv, false)).last);
}

TEST_CASE("parseBrowserAnswer accepts an empty list and a name without an end") {
    CHECK(parseBrowserAnswer(makeAnswer(""sv, true)).names.empty());
    CHECK(parseBrowserAnswer(makeAnswer("A\0B"sv, true)).names ==
          std::vector<std::string>{"A", "B"});
}

TEST_CASE("parseBrowserAnswer accepts the short answer of WinFrame 1.6") {
    std::vector<std::uint8_t> packet(36);
    packet[0] = 36;
    packet[30] = 1;
    const BrowserAnswer answer = parseBrowserAnswer(packet);
    CHECK(answer.names.empty());
    CHECK(answer.last);
}

TEST_CASE("parseBrowserAnswer refuses each length that is not correct") {
    const std::vector<std::uint8_t> packet = makeAnswer("Notepad\0"sv, true);
    for (std::size_t size = 0; size < packet.size(); ++size) {
        CHECK_THROWS_AS(parseBrowserAnswer(std::span(packet).first(size)), ProtocolError);
    }
    std::vector<std::uint8_t> shorter = packet;
    shorter[0] = 35;
    CHECK_THROWS_AS(parseBrowserAnswer(shorter), ProtocolError);
}
