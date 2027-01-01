// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "input.h"

using namespace solidvnc;
using namespace solidvnc::rdp;
using Kind = Key::Kind;

namespace {

constexpr std::uint32_t kControl = 0xFFE3;
constexpr std::uint32_t kShift = 0xFFE1;

/**
 * Make a list with one event.
 * @param kind    How the protocol gives the key.
 * @param code    The code.
 * @param down    True if the key goes down.
 * @param repeat  True if the key was down before.
 */
std::vector<KeyEvent> one(Kind kind, std::uint16_t code, bool down, bool repeat = false) {
    return {{{kind, code}, down, repeat}};
}

}  // namespace

TEST_CASE("Text goes to an RDP server as characters") {
    KeyTranslator keys;
    CHECK(keys.translate('a', true) == one(Kind::Character, 'a', true));
    CHECK(keys.translate('a', true) == one(Kind::Character, 'a', true, true));
    CHECK(keys.translate('a', false) == one(Kind::Character, 'a', false));
    CHECK(keys.translate('a', false).empty());
    CHECK(keys.translate(0xE9, true) == one(Kind::Character, 0xE9, true));
    CHECK(keys.translate(0x010003C0, true) == one(Kind::Character, 0x3C0, true));
    // A character above U+FFFF has two units.
    CHECK(keys.translate(0x0101F600, true) ==
          std::vector<KeyEvent>{{{Kind::Character, 0xD83D}, true, false},
                                {{Kind::Character, 0xDE00}, true, false}});
}

TEST_CASE("Shortcuts and special keys go to an RDP server as positions") {
    KeyTranslator keys;
    CHECK(keys.translate(kControl, true) == one(Kind::Position, 0x1D, true));
    CHECK(keys.translate('c', true) == one(Kind::Position, 0x2E, true));
    // The end of the key is the same as its start, also without Ctrl.
    CHECK(keys.translate(kControl, false) == one(Kind::Position, 0x1D, false));
    CHECK(keys.translate('c', false) == one(Kind::Position, 0x2E, false));

    // Shift makes a character, and not a shortcut.
    CHECK(keys.translate(kShift, true) == one(Kind::Position, 0x2A, true));
    CHECK(keys.translate('A', true) == one(Kind::Character, 'A', true));

    CHECK(keys.translate(' ', true) == one(Kind::Position, 0x39, true));
    CHECK(keys.translate(0xFF0D, true) == one(Kind::Position, 0x1C, true));
    CHECK(keys.translate(0xFF54, true) == one(Kind::Position, 0x150, true));
    CHECK(keys.translate(0xFFFF, true) == one(Kind::Position, 0x153, true));
    CHECK(keys.translate(0xFFC9, true) == one(Kind::Position, 0x58, true));
    CHECK(keys.translate(0xFFB7, true) == one(Kind::Position, 0x47, true));
    CHECK(keys.translate(0xFFEB, true) == one(Kind::Position, 0x15B, true));
    CHECK(keys.translate(0xFF13, true) == one(Kind::Pause, 0, true));
    CHECK(keys.translate(0xFF7F, true).empty());  // Num Lock stays on.
    CHECK(keys.translate(0xFE03, true).empty());  // AltGr already made the character.
}

TEST_CASE("A server without characters gets the positions of a US keyboard") {
    KeyTranslator keys;
    keys.acceptCharacters(false);
    const std::pair<char, std::uint16_t> known[] = {
        {'1', 0x02}, {'!', 0x02}, {'=', 0x0D}, {'q', 0x10}, {'}', 0x1B}, {'a', 0x1E},
        {'"', 0x28}, {'`', 0x29}, {'\\', 0x2B}, {'z', 0x2C}, {'M', 0x32}, {'/', 0x35}};
    for (const auto& [character, code] : known) {
        CAPTURE(character);
        CHECK(keys.translate(static_cast<std::uint8_t>(character), true) ==
              one(Kind::Position, code, true));
    }
    CHECK(keys.translate(0xE9, true).empty());
}

TEST_CASE("The mouse data for an RDP server has one event for each change") {
    MouseTranslator mouse;
    using Events = std::vector<MouseEvent>;
    CHECK(mouse.translate({5, 6}, 0) == Events{{0x0800, 5, 6}});
    CHECK(mouse.translate({5, 6}, kLeftButton) == Events{{0x9000, 5, 6}});
    CHECK(mouse.translate({5, 6}, kLeftButton).empty());
    CHECK(mouse.translate({7, 6}, kRightButton) ==
          Events{{0x0800, 7, 6}, {0x1000, 7, 6}, {0xA000, 7, 6}});
    CHECK(mouse.translate({7, 6}, 0) == Events{{0x2000, 7, 6}});
    CHECK(mouse.translate({7, 6}, kWheelUp) == Events{{0x0278, 7, 6}});
    CHECK(mouse.translate({7, 6}, 0).empty());
    CHECK(mouse.translate({7, 6}, kWheelDown) == Events{{0x0388, 7, 6}});
    CHECK(mouse.translate({-1, 70000}, 0) == Events{{0x0800, 0, 0xFFFF}});
}
