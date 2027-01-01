// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "little_endian.h"

namespace solidvnc::ica {

/**
 * Expands the compressed data of a server.
 *
 * The method is LZW with small codes for frequent bytes. The dictionary
 * continues from one packet to the next one, and docs/ica.md describes the
 * format.
 */
class Expander {
public:
    /** Make an empty dictionary. */
    Expander() { reset(); }

    /** Remove all of the strings from the dictionary. */
    void reset();

    /**
     * Expand one packet.
     * @param data  The compressed data.
     * @param out   Receives the result after its contents.
     * @throws ProtocolError  The data is not correct.
     */
    void expand(std::span<const std::uint8_t> data, Bytes& out);

private:
    static constexpr int kSingles = 0x100;  ///< The codes of the single bytes come first.
    static constexpr int kCodes = 0x800;    ///< The number of codes.

    /** A string is a shorter string with one more byte. */
    struct Entry {
        std::uint16_t prefix = 0;
        std::uint16_t length = 0;
        std::uint8_t first = 0;
        std::uint8_t last = 0;
    };

    /**
     * Add the string of a code to the result.
     * @param code  The code.
     * @param out   The result.
     */
    void append(int code, Bytes& out) const;

    std::array<Entry, kCodes> entries_{};
    int next_ = kSingles;  ///< The code for the next new string.
    int limit_ = 0;        ///< The codes become longer when this number of strings is in use.
    int bits_ = 0;         ///< The number of bits in a code for a string.
};

}  // namespace solidvnc::ica
