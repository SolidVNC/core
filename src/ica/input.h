// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>

#include "little_endian.h"
#include "solidvnc/base/geometry.h"

namespace solidvnc::ica {

/**
 * Changes key symbols to the scan codes of a PC keyboard.
 *
 * A Citrix server wants the position of a key on a US keyboard. The user
 * can have a different keyboard, thus this class also changes the shift key
 * if that is necessary for a character.
 */
class Keyboard {
public:
    /**
     * Make the commands for a key.
     * @param keysym  The X11 key symbol.
     * @param down    True if the key goes down.
     * @return The commands. They are empty if a PC keyboard does not have the key.
     */
    Bytes key(std::uint32_t keysym, bool down);

private:
    bool leftShift_ = false;
    bool rightShift_ = false;
    int modifiers_ = 0;  ///< The Ctrl, Alt and Windows keys that are down, one bit for each.
};

/** Changes the position and the buttons of the mouse to commands. */
class Mouse {
public:
    /**
     * Make the commands for new mouse data.
     * @param position  The position on the remote screen.
     * @param buttons   The PointerButton values of the buttons that are down.
     * @param screen    The size of the remote screen.
     * @return The commands. They are empty if there is no change.
     */
    Bytes move(Point position, std::uint8_t buttons, Size screen);

private:
    Point position_{-1, -1};
    std::uint8_t buttons_ = 0;
};

}  // namespace solidvnc::ica
