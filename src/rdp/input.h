// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The input events of a viewer, as the RDP protocol wants them.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "solidvnc/base/session.h"

namespace solidvnc::rdp {

/** One key of an RDP keyboard. */
struct Key {
    /** How the protocol gives the key. */
    enum class Kind : std::uint8_t {
        Position,   ///< The position on the keyboard. The server uses its layout.
        Character,  ///< One UTF-16 unit. The layout of the server is not important.
        Pause,      ///< The Pause key, which has its own sequence.
    };

    Kind kind = Kind::Position;
    std::uint16_t code = 0;  ///< A scan code, with 0x100 for an extended key, or a UTF-16 unit.

    bool operator==(const Key&) const = default;
};

/** A key that goes down or up. */
struct KeyEvent {
    Key key;
    bool down = false;
    bool repeat = false;  ///< True if the key was already down.

    bool operator==(const KeyEvent&) const = default;
};

/**
 * Changes X11 key symbols to RDP keys.
 *
 * A viewer sends characters, but Windows wants key positions. Text goes as
 * characters, thus the layout of the server is not important. A shortcut
 * such as Ctrl+C must go as positions. For these the class uses the
 * positions of a US keyboard, and the session asks for this layout.
 */
class KeyTranslator {
public:
    /**
     * Tell if the server accepts characters.
     * @param accepted  False to use only positions.
     */
    void acceptCharacters(bool accepted) noexcept { characters_ = accepted; }

    /**
     * Change one key.
     * @param keysym  The X11 key symbol.
     * @param down    True if the key goes down.
     * @return The events to send. There are none for a key that RDP does not have.
     */
    std::vector<KeyEvent> translate(std::uint32_t keysym, bool down);

private:
    /**
     * Find the keys for a symbol. A character above U+FFFF needs two.
     * @param keysym  The X11 key symbol.
     */
    std::vector<Key> find(std::uint32_t keysym) const;

    /** Tell if a key is down that makes a shortcut from the next key. */
    bool shortcut() const;

    /** The keys that are down. The key-up event must be the same as the key-down event. */
    std::map<std::uint32_t, std::vector<Key>> held_;
    bool characters_ = true;
};

/** One mouse event. */
struct MouseEvent {
    std::uint16_t flags = 0;
    std::uint16_t x = 0;
    std::uint16_t y = 0;

    bool operator==(const MouseEvent&) const = default;
};

/** Changes the button states of a viewer to RDP mouse events. */
class MouseTranslator {
public:
    /**
     * Change one pointer message.
     * @param position  The position in the remote picture.
     * @param buttons   The PointerButton values of the buttons that are down.
     */
    std::vector<MouseEvent> translate(Point position, std::uint8_t buttons);

private:
    std::optional<Point> position_;
    std::uint8_t buttons_ = 0;
};

}  // namespace solidvnc::rdp
