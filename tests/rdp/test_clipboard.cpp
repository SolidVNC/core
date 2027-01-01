// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "clipboard.h"

using namespace solidvnc::rdp;

TEST_CASE("The clipboard text of Windows has UTF-16 units and CR LF") {
    CHECK(toWindowsText("a\nb") ==
          std::vector<std::uint8_t>{'a', 0, '\r', 0, '\n', 0, 'b', 0, 0, 0});
    // CR LF does not get a second CR.
    CHECK(toWindowsText("\r\n") == std::vector<std::uint8_t>{'\r', 0, '\n', 0, 0, 0});
    CHECK(toWindowsText("") == std::vector<std::uint8_t>{0, 0});
}

TEST_CASE("Clipboard text is the same after a change to Windows and back") {
    for (const std::string text : {"", "one\ntwo\n", "\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80"}) {
        const std::vector<std::uint8_t> data = toWindowsText(text);
        CHECK(fromWindowsText(data.data(), data.size()) == text);
    }
    // The last byte has no second half, and there is no 0 at the end.
    const std::uint8_t odd[] = {'x', 0, 'y'};
    CHECK(fromWindowsText(odd, sizeof odd) == "x");
}
