// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "input.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace solidvnc::rdp {
namespace {

constexpr std::uint16_t kExtended = 0x100;

/** A row of the main part of a US keyboard. */
struct Row {
    std::uint16_t first;  ///< The scan code of the first key. The next keys have the next codes.
    std::string_view plain;
    std::string_view shifted;
};

constexpr Row kRows[] = {
    {0x02, "1234567890-=", "!@#$%^&*()_+"},
    {0x10, "qwertyuiop[]", "QWERTYUIOP{}"},
    {0x1E, "asdfghjkl;'`", "ASDFGHJKL:\"~"},
    {0x2B, "\\zxcvbnm,./", "|ZXCVBNM<>?"},
    {0x39, " ", " "},
};

/** Keys with symbols that follow each other, and their scan codes. */
struct Group {
    std::uint32_t firstSymbol;
    std::vector<std::uint16_t> codes;  ///< 0 is a symbol without a key.
};

/** Get the keys that do not make a character. */
const std::vector<Group>& functionKeys() {
    constexpr std::uint16_t E = kExtended;
    static const std::vector<Group> groups{
        {0xFF08, {0x0E, 0x0F}},                              // BackSpace, Tab
        {0xFF0D, {0x1C}},                                    // Return
        {0xFF14, {0x46, 0x54}},                              // Scroll_Lock, Sys_Req
        {0xFF1B, {0x01}},                                    // Escape
        {0xFF50, {E | 0x47, E | 0x4B, E | 0x48, E | 0x4D,    // Home, Left, Up, Right
                  E | 0x50, E | 0x49, E | 0x51, E | 0x4F}},  // Down, Prior, Next, End
        {0xFF61, {E | 0x37, 0, E | 0x52}},                   // Print, Execute, Insert
        {0xFF67, {E | 0x5D, 0, 0, 0, E | 0x46}},             // Menu, ..., Break
        {0xFF8D, {E | 0x1C}},                                // KP_Enter
        {0xFF95, {E | 0x47, E | 0x4B, E | 0x48, E | 0x4D,    // The same keys without Num Lock
                  E | 0x50, E | 0x49, E | 0x51, E | 0x4F,
                  0x4C, E | 0x52, E | 0x53}},                // KP_Begin, KP_Insert, KP_Delete
        {0xFFAA, {0x37, 0x4E, 0x53, 0x4A, 0x53, E | 0x35,    // KP_Multiply ... KP_Divide
                  0x52, 0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49}},  // KP_0 ... KP_9
        {0xFFBE, {0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58,
                  0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E,
                  0x76}},                                    // F1 ... F24
        {0xFFE1, {0x2A, 0x36, 0x1D, E | 0x1D, 0x3A, 0,       // Shift, Control, Caps_Lock
                  E | 0x5B, E | 0x5C, 0x38, E | 0x38,        // Meta, Alt
                  E | 0x5B, E | 0x5C}},                      // Super
        {0xFFFF, {E | 0x53}},                                // Delete
        {0xFE20, {0x0F}},                                    // ISO_Left_Tab
        {0x1008FF11, {E | 0x2E, E | 0x20, E | 0x30,          // The sound volume
                      E | 0x22, E | 0x24, E | 0x10, E | 0x19}},  // Play, Stop, Prev, Next
    };
    return groups;
}

/**
 * Find a key that does not make a character.
 * @param keysym  The X11 key symbol.
 */
std::optional<std::uint16_t> functionKey(std::uint32_t keysym) {
    for (const Group& group : functionKeys()) {
        const std::uint32_t index = keysym - group.firstSymbol;
        if (index < group.codes.size() && group.codes[index] != 0) return group.codes[index];
    }
    return std::nullopt;
}

/**
 * Find the position of a character on a US keyboard.
 * @param character  The character.
 */
std::optional<std::uint16_t> positionOf(char32_t character) {
    if (character > 0x7E) return std::nullopt;
    for (const Row& row : kRows) {
        for (const std::string_view keys : {row.plain, row.shifted}) {
            const std::size_t index = keys.find(static_cast<char>(character));
            if (index != keys.npos) return static_cast<std::uint16_t>(row.first + index);
        }
    }
    return std::nullopt;
}

/**
 * Get the character of a key symbol, or 0.
 * @param keysym  The X11 key symbol.
 */
char32_t characterOf(std::uint32_t keysym) {
    if ((keysym >= 0x20 && keysym <= 0x7E) || (keysym >= 0xA0 && keysym <= 0xFF)) return keysym;
    if (keysym == 0x20AC) return keysym;  // EuroSign
    if (keysym >= 0x01000100 && keysym <= 0x0110FFFF) return keysym - 0x01000000;
    return 0;
}

// The flags of the mouse events, from the RDP specification (MS-RDPBCGR 2.2.8.1.1.3.1.1.3).
constexpr std::uint16_t kSideWheel = 0x0400;
constexpr std::uint16_t kWheel = 0x0200;
constexpr std::uint16_t kMove = 0x0800;
constexpr std::uint16_t kDown = 0x8000;
constexpr std::uint16_t kForward = 120;          ///< One step of a wheel.
constexpr std::uint16_t kBack = 0x0200 - 120;    ///< The same with 9 bits and a sign.

/** A mouse button and its flag. */
struct Button {
    PointerButton button;
    std::uint16_t flags;
    bool wheel;  ///< Only the start of the push is an event.
};

constexpr Button kButtons[] = {
    {kLeftButton, 0x1000, false},
    {kRightButton, 0x2000, false},
    {kMiddleButton, 0x4000, false},
    {kWheelUp, kWheel | kForward, true},
    {kWheelDown, kWheel | kBack, true},
    {kWheelLeft, kSideWheel | kBack, true},
    {kWheelRight, kSideWheel | kForward, true},
};

/**
 * Limit a position to the values that the protocol can send.
 * @param value  The position.
 */
std::uint16_t clampPosition(int value) {
    return static_cast<std::uint16_t>(std::clamp(value, 0, 0xFFFF));
}

}  // namespace

bool KeyTranslator::shortcut() const {
    return std::any_of(held_.begin(), held_.end(), [](const auto& item) {
        return item.first == 0xFFE3 || item.first == 0xFFE4 ||  // Control
               (item.first >= 0xFFE7 && item.first <= 0xFFEC);  // Meta, Alt, Super
    });
}

std::vector<Key> KeyTranslator::find(std::uint32_t keysym) const {
    if (keysym == 0xFF13) return {{Key::Kind::Pause, 0}};
    if (const auto code = functionKey(keysym)) return {{Key::Kind::Position, *code}};

    const char32_t character = characterOf(keysym);
    if (character == 0) return {};
    // A button on the screen reacts only to the position of the space bar.
    if (!characters_ || shortcut() || character == U' ') {
        if (const auto code = positionOf(character)) return {{Key::Kind::Position, *code}};
    }
    if (!characters_) return {};
    if (character < 0x10000) {
        return {{Key::Kind::Character, static_cast<std::uint16_t>(character)}};
    }
    const char32_t rest = character - 0x10000;
    return {{Key::Kind::Character, static_cast<std::uint16_t>(0xD800 + (rest >> 10))},
            {Key::Kind::Character, static_cast<std::uint16_t>(0xDC00 + (rest & 0x3FF))}};
}

std::vector<KeyEvent> KeyTranslator::translate(std::uint32_t keysym, bool down) {
    const auto held = held_.find(keysym);
    const bool repeat = held != held_.end();
    std::vector<Key> keys;
    if (repeat) {
        keys = held->second;
        if (!down) held_.erase(held);
    } else if (down) {
        keys = find(keysym);
        if (!keys.empty()) held_.emplace(keysym, keys);
    }
    std::vector<KeyEvent> events;
    for (const Key& key : keys) events.push_back({key, down, down && repeat});
    return events;
}

std::vector<MouseEvent> MouseTranslator::translate(Point position, std::uint8_t buttons) {
    const std::uint16_t x = clampPosition(position.x);
    const std::uint16_t y = clampPosition(position.y);
    std::vector<MouseEvent> events;
    if (position_ != position) events.push_back({kMove, x, y});
    for (const Button& item : kButtons) {
        const bool down = (buttons & item.button) != 0;
        if (down == ((buttons_ & item.button) != 0)) continue;
        if (item.wheel) {
            if (down) events.push_back({item.flags, x, y});
        } else {
            events.push_back({static_cast<std::uint16_t>(item.flags | (down ? kDown : 0)), x, y});
        }
    }
    position_ = position;
    buttons_ = buttons;
    return events;
}

}  // namespace solidvnc::rdp
