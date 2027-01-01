// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <stdexcept>
#include <string_view>

#include "solidvnc/base/error.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/ica/framing.h"

using namespace solidvnc;
using namespace solidvnc::ica;

namespace {

/**
 * Tell if readGreeting() accepts some server data.
 * @param data  The data.
 */
bool accepts(std::string_view data) {
    ReplayStream stream(std::vector<std::uint8_t>(data.begin(), data.end()));
    return readGreeting(stream);
}

}  // namespace

TEST_CASE("The header agrees with the example of Citrix") {
    // 1320 bytes with a high priority, from "ICA Priority Packet Tagging".
    const std::array<std::uint8_t, 2> bytes{0x28, 0x05};
    const BufferHeader header{1320, Priority::High};
    CHECK(encodeHeader(header, HeaderStyle::Priority) == bytes);
    CHECK(decodeHeader(bytes, HeaderStyle::Priority) == header);
    CHECK(decodeHeader(bytes, HeaderStyle::Plain) == header);
}

TEST_CASE("The header keeps each priority") {
    for (const auto priority :
         {Priority::High, Priority::Medium, Priority::Low, Priority::Background}) {
        const BufferHeader header{kMaxBuffer, priority};
        const auto bytes = encodeHeader(header, HeaderStyle::Priority);
        CHECK((bytes[1] >> 6) == static_cast<int>(priority));
        CHECK(decodeHeader(bytes, HeaderStyle::Priority) == header);
    }
}

TEST_CASE("The header refuses values that are not correct") {
    CHECK_THROWS_AS(encodeHeader({kMaxBuffer + 1, Priority::High}, HeaderStyle::Priority),
                    std::invalid_argument);
    CHECK_THROWS_AS(encodeHeader({1, Priority::Low}, HeaderStyle::Plain), std::invalid_argument);
    CHECK_THROWS_AS(decodeHeader({0xFF, 0x3F}, HeaderStyle::Priority), ProtocolError);
    // In the plain style, the priority bits are a part of the length.
    CHECK_THROWS_AS(decodeHeader({0x28, 0x45}, HeaderStyle::Plain), ProtocolError);
}

TEST_CASE("readGreeting finds an ICA server") {
    using namespace std::string_view_literals;
    CHECK(accepts("\x7f\x7f" "ICA\0"sv));
    CHECK(accepts("\x7f\x7f" "ICA\0\x7f\x7f" "ICA\0"sv));
    CHECK_FALSE(accepts(""sv));
    CHECK_FALSE(accepts("\x7f\x7f" "IC"sv));
    CHECK_FALSE(accepts("RFB 003.008\n"sv));
    CHECK_FALSE(accepts("SSH"sv));
}
