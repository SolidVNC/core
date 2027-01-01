// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <vector>

namespace solidvnc::ica {

/** The bytes of a message. */
using Bytes = std::vector<std::uint8_t>;

/**
 * Add a little-endian number.
 * @param out    The message.
 * @param value  The number.
 * @param count  The number of bytes, from 1 to 4.
 */
inline void putNumber(Bytes& out, std::uint32_t value, int count) {
    for (int i = 0; i < count; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}

/**
 * Get a little-endian number of 16 bits.
 * @param data  The two bytes.
 */
constexpr std::uint16_t readU16(const std::uint8_t* data) {
    return static_cast<std::uint16_t>(data[0] | data[1] << 8);
}

}  // namespace solidvnc::ica
