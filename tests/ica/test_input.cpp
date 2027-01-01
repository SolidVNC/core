// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "input.h"
#include "solidvnc/base/session.h"

using namespace solidvnc;
using namespace solidvnc::ica;

namespace {

constexpr std::uint32_t kShift = 0xFFE1;
constexpr std::uint32_t kRightShift = 0xFFE2;
constexpr std::uint32_t kCtrl = 0xFFE3;

}  // namespace

TEST_CASE("The keyboard sends scan codes") {
    Keyboard keyboard;
    CHECK(keyboard.key('a', true) == Bytes{0x0A, 0x1E});
    CHECK(keyboard.key('a', false) == Bytes{0x0A, 0x9E});
    CHECK(keyboard.key(' ', true) == Bytes{0x0A, 0x39});
    CHECK(keyboard.key(0xFF0D, true) == Bytes{0x0A, 0x1C});
    CHECK(keyboard.key(0xFFBE, true) == Bytes{0x0A, 0x3B});
    CHECK(keyboard.key(0xFFC9, true) == Bytes{0x0A, 0x58});
    // The arrow keys have two codes.
    CHECK(keyboard.key(0xFF51, true) == Bytes{0x0B, 2, 0xE0, 0x4B});
    CHECK(keyboard.key(0xFF51, false) == Bytes{0x0B, 2, 0xE0, 0xCB});
    // The digits of the keypad do not need Num Lock.
    CHECK(keyboard.key(0xFFB7, true) == keyboard.key('7', true));
    // A PC keyboard does not have these keys. The server must not get Caps Lock.
    CHECK(keyboard.key(0x20AC, true).empty());
    CHECK(keyboard.key(0xFFE5, true).empty());
}

TEST_CASE("The keyboard changes the shift key for a character") {
    Keyboard keyboard;
    CHECK(keyboard.key('A', true) == Bytes{0x0B, 3, 0x2A, 0x1E, 0xAA});
    CHECK(keyboard.key('A', false) == Bytes{0x0A, 0x9E});
    keyboard.key(kShift, true);
    CHECK(keyboard.key('A', true) == Bytes{0x0A, 0x1E});
    // On a different keyboard, a character can need the shift key that a US keyboard does not need.
    CHECK(keyboard.key('/', true) == Bytes{0x0B, 3, 0xAA, 0x35, 0x2A});
    keyboard.key(kRightShift, true);
    CHECK(keyboard.key('/', true) == Bytes{0x0B, 5, 0xAA, 0xB6, 0x35, 0x2A, 0x36});
    keyboard.key(kRightShift, false);
    keyboard.key(kShift, false);
    // With Ctrl, the position of the key is important.
    keyboard.key(kCtrl, true);
    CHECK(keyboard.key('C', true) == Bytes{0x0A, 0x2E});
    keyboard.key(kCtrl, false);
    CHECK(keyboard.key('C', true) == Bytes{0x0B, 3, 0x2A, 0x2E, 0xAA});
}

TEST_CASE("The mouse sends each change") {
    Mouse mouse;
    const Size screen{640, 480};
    // The client of Citrix sent 7F34 for this column.
    CHECK(mouse.move({318, 176}, 0, screen) == Bytes{0x0D, 0x66, 0x7F, 0x22, 0x5E, 1});
    CHECK(mouse.move({318, 176}, 0, screen).empty());
    CHECK(mouse.move({318, 176}, kLeftButton, screen) == Bytes{0x0D, 0x66, 0x7F, 0x22, 0x5E, 2});
    const Bytes both = mouse.move({0, 0}, kRightButton | kMiddleButton, screen);
    REQUIRE(both.size() == 4 * 6);
    CHECK(both[5] == 1);
    CHECK(both[11] == 4);
    CHECK(both[17] == 8);
    CHECK(both[23] == 32);
    // A position that is not on the screen goes to the edge.
    const Bytes edge = mouse.move({9000, -5}, kRightButton | kMiddleButton, screen);
    CHECK(edge == Bytes{0x0D, 0xCC, 0xFF, 0x44, 0, 1});
    CHECK(Mouse().move({1, 1}, 0, {}).empty());
}
