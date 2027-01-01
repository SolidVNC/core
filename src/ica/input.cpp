// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/ica.md describes the commands.
#include "input.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <string_view>

#include "commands.h"
#include "solidvnc/base/session.h"

namespace solidvnc::ica {
namespace {

constexpr std::uint8_t kReleased = 0x80;
constexpr std::uint8_t kExtended = 0xE0;  ///< The byte before the code of a newer key.
constexpr std::uint8_t kLeftShift = 0x2A;
constexpr std::uint8_t kRightShift = 0x36;

/** The position of a key, and how it operates. */
struct Key {
    std::uint8_t code = 0;
    bool extended = false;
    std::optional<bool> shift{};  ///< The shift key that the character needs, if that is important.
    int modifier = 0;           ///< The bit of a Ctrl, Alt or Windows key.
};

/** A row of characters on a US keyboard. */
struct CharacterRow {
    std::uint8_t firstCode;
    std::string_view plain;
    std::string_view shifted;
};

constexpr CharacterRow kRows[] = {
    {0x02, "1234567890-=", "!@#$%^&*()_+"}, {0x10, "qwertyuiop[]", "QWERTYUIOP{}"},
    {0x1E, "asdfghjkl;'`", "ASDFGHJKL:\"~"}, {0x2B, "\\zxcvbnm,./", "|ZXCVBNM<>?"},
};

/** A key that is not a character. */
struct SpecialKey {
    std::uint16_t keysym;
    std::uint8_t code;
    bool extended = false;
    int modifier = 0;
};

constexpr SpecialKey kSpecialKeys[] = {
    {0x0020, 0x39},              // Space
    {0xFF08, 0x0E},              // Backspace
    {0xFF09, 0x0F},              // Tab
    {0xFE20, 0x0F},              // Tab with the shift key
    {0xFF0D, 0x1C},              // Return
    {0xFF1B, 0x01},              // Escape
    {0xFF14, 0x46},              // Scroll Lock
    {0xFF50, 0x47, true},        // Home
    {0xFF51, 0x4B, true},        // Left
    {0xFF52, 0x48, true},        // Up
    {0xFF53, 0x4D, true},        // Right
    {0xFF54, 0x50, true},        // Down
    {0xFF55, 0x49, true},        // Page Up
    {0xFF56, 0x51, true},        // Page Down
    {0xFF57, 0x4F, true},        // End
    {0xFF61, 0x37, true},        // Print Screen
    {0xFF63, 0x52, true},        // Insert
    {0xFFFF, 0x53, true},        // Delete
    {0xFF67, 0x5D, true},        // Menu
    {0xFF8D, 0x1C, true},        // Keypad: Enter
    {0xFF95, 0x47, true},        // Keypad: Home
    {0xFF96, 0x4B, true},        // Keypad: Left
    {0xFF97, 0x48, true},        // Keypad: Up
    {0xFF98, 0x4D, true},        // Keypad: Right
    {0xFF99, 0x50, true},        // Keypad: Down
    {0xFF9A, 0x49, true},        // Keypad: Page Up
    {0xFF9B, 0x51, true},        // Keypad: Page Down
    {0xFF9C, 0x4F, true},        // Keypad: End
    {0xFF9D, 0x4C},              // Keypad: the key in the center
    {0xFF9E, 0x52, true},        // Keypad: Insert
    {0xFF9F, 0x53, true},        // Keypad: Delete
    {0xFFAA, 0x37},              // Keypad: *
    {0xFFAB, 0x4E},              // Keypad: +
    {0xFFAD, 0x4A},              // Keypad: -
    {0xFFAF, 0x35, true},        // Keypad: /
    {0xFFE1, kLeftShift},        // Left Shift
    {0xFFE2, kRightShift},       // Right Shift
    {0xFFE3, 0x1D, false, 1},    // Left Ctrl
    {0xFFE4, 0x1D, true, 2},     // Right Ctrl
    {0xFFE9, 0x38, false, 4},    // Left Alt
    {0xFFEA, 0x38, true, 8},     // Right Alt
    {0xFFE7, 0x38, false, 4},    // Left Meta
    {0xFFE8, 0x38, true, 8},     // Right Meta
    {0xFFEB, 0x5B, true, 16},    // Left Windows
    {0xFFEC, 0x5C, true, 32},    // Right Windows
};

/**
 * Find a character on the keyboard.
 * @param character  The character.
 */
std::optional<Key> findCharacter(char character) {
    for (const CharacterRow& row : kRows) {
        for (const bool shifted : {false, true}) {
            const auto index = (shifted ? row.shifted : row.plain).find(character);
            if (index == std::string_view::npos) continue;
            return Key{static_cast<std::uint8_t>(row.firstCode + index), false, shifted};
        }
    }
    return std::nullopt;
}

/**
 * Find a key.
 * @param keysym  The X11 key symbol.
 */
std::optional<Key> findKey(std::uint32_t keysym) {
    constexpr std::uint32_t kKeypadDigits = 0xFFB0;
    constexpr std::uint32_t kF1 = 0xFFBE;
    constexpr std::uint32_t kF11 = 0xFFC8;
    constexpr std::uint32_t kF12 = 0xFFC9;
    const auto special =
        std::find_if(std::begin(kSpecialKeys), std::end(kSpecialKeys),
                     [&](const SpecialKey& key) { return key.keysym == keysym; });
    if (special != std::end(kSpecialKeys)) {
        return Key{special->code, special->extended, std::nullopt, special->modifier};
    }
    if (keysym > 0x20 && keysym < 0x7F) return findCharacter(static_cast<char>(keysym));
    // The digits of the keypad need Num Lock on the server. The other digits always operate.
    if (keysym >= kKeypadDigits && keysym < kKeypadDigits + 10) {
        return findCharacter(static_cast<char>('0' + keysym - kKeypadDigits));
    }
    if (keysym == 0xFFAE || keysym == 0xFFAC) return findCharacter(keysym == 0xFFAE ? '.' : ',');
    if (keysym >= kF1 && keysym < kF11) {
        return Key{static_cast<std::uint8_t>(0x3B + keysym - kF1)};
    }
    if (keysym == kF11 || keysym == kF12) return Key{static_cast<std::uint8_t>(0x57 + keysym - kF11)};
    return std::nullopt;
}

}  // namespace

Bytes Keyboard::key(std::uint32_t keysym, bool down) {
    const std::optional<Key> key = findKey(keysym);
    if (!key) return {};
    Bytes codes;
    /** Add the change of one key. */
    const auto add = [&](std::uint8_t code, bool pushed) {
        codes.push_back(pushed ? code : code | kReleased);
    };
    /** Change the shift keys that the user holds. */
    const auto setShift = [&](bool pushed) {
        if (leftShift_) add(kLeftShift, pushed);
        if (rightShift_) add(kRightShift, pushed);
    };
    const auto addKey = [&] {
        if (key->extended) codes.push_back(kExtended);
        add(key->code, down);
    };

    if (!key->extended && key->code == kLeftShift) leftShift_ = down;
    if (!key->extended && key->code == kRightShift) rightShift_ = down;
    modifiers_ = down ? modifiers_ | key->modifier : modifiers_ & ~key->modifier;

    const bool shift = leftShift_ || rightShift_;
    // With Ctrl or Alt, the position of the key is important, not the character.
    if (!down || modifiers_ != 0 || !key->shift || *key->shift == shift) {
        addKey();
    } else if (*key->shift) {
        add(kLeftShift, true);
        addKey();
        add(kLeftShift, false);
    } else {
        setShift(false);
        addKey();
        setShift(true);
    }
    Bytes commands;
    if (codes.size() == 1) {
        commands.push_back(kOneKey);
    } else {
        commands = {kKeys, static_cast<std::uint8_t>(codes.size())};
    }
    commands.insert(commands.end(), codes.begin(), codes.end());
    return commands;
}

Bytes Mouse::move(Point position, std::uint8_t buttons, Size screen) {
    constexpr int kMoved = 1;
    struct Button {
        PointerButton button;
        int down;
        int up;
    };
    constexpr Button kButtons[] = {
        {kLeftButton, 2, 4}, {kRightButton, 8, 16}, {kMiddleButton, 32, 64}};
    if (screen.area() == 0) return {};

    Bytes commands;
    const auto add = [&](int flags) {
        // The server has 65536 steps for each axis. Use the center of the pixel.
        const auto scale = [](int value, int size) {
            const std::int64_t center = std::int64_t{std::clamp(value, 0, size - 1)} * 2 + 1;
            return static_cast<std::uint32_t>(center * 0x8000 / size);
        };
        commands.push_back(kOneMouseEvent);
        putNumber(commands, scale(position.x, screen.width), 2);
        putNumber(commands, scale(position.y, screen.height), 2);
        commands.push_back(static_cast<std::uint8_t>(flags));
    };
    if (position != position_) add(kMoved);
    for (const Button& button : kButtons) {
        if ((buttons ^ buttons_) & button.button) {
            add(buttons & button.button ? button.down : button.up);
        }
    }
    position_ = position;
    buttons_ = buttons;
    return commands;
}

}  // namespace solidvnc::ica
