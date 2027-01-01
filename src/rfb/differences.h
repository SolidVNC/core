// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Differences between pixels, for photos and smooth colors. Each byte of a
// pixel becomes the difference from a prediction: the average of the pixels to
// the left and above. The first row uses the left pixel, the first column uses
// the pixel above, and the first pixel of a tile uses 0.
//
// These functions calculate the four bytes of a 32-bit value together. Each
// byte has its own result, from 0 to 255.
#pragma once

#include <cstdint>

namespace solidvnc::rfb {

inline constexpr int kDifferenceBytes = 3;  ///< The bytes of each pixel that the tiles have.

/**
 * Get the average of each byte, without the part after the decimal point.
 * @param a  The first value.
 * @param b  The second value.
 */
constexpr std::uint32_t averageBytes(std::uint32_t a, std::uint32_t b) {
    return (a & b) + ((a ^ b) >> 1 & 0x7F7F7F7F);
}

/**
 * Add each byte.
 * @param a  The first value.
 * @param b  The second value.
 */
constexpr std::uint32_t addBytes(std::uint32_t a, std::uint32_t b) {
    return ((a & 0x7F7F7F7F) + (b & 0x7F7F7F7F)) ^ ((a ^ b) & 0x80808080);
}

/**
 * Subtract each byte.
 * @param a  The first value.
 * @param b  The value to subtract.
 */
constexpr std::uint32_t subtractBytes(std::uint32_t a, std::uint32_t b) {
    return ((a | 0x80808080) - (b & 0x7F7F7F7F)) ^ ((a ^ ~b) & 0x80808080);
}

}  // namespace solidvnc::rfb
