// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The compression methods of the pictures that each RDP server can send.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "pdu.h"
#include "solidvnc/base/framebuffer.h"

namespace solidvnc::rdp {

/** The colors of a screen with 256 colors. */
using Palette = std::array<Pixel, 256>;

/** One part of the screen, as the server sends it. */
struct Bitmap {
    Size size;
    int colorBits = 0;        ///< 8, 15, 16, 24 or 32.
    bool compressed = false;  ///< With 32 bits this is the planar method, or else the run lengths.
    ByteView data;
};

/**
 * Decode bitmaps. The object keeps its memory for the next bitmap.
 */
class BitmapDecoder {
public:
    /**
     * Decode a bitmap.
     * @param bitmap   The bitmap. Its size must be less than 65536 in each direction.
     * @param palette  The colors for a bitmap with 8 bits.
     * @return The pixels from the top to the bottom. They are correct until the next call.
     * @throws ProtocolError  The data is not correct.
     */
    const std::vector<Pixel>& decode(const Bitmap& bitmap, const Palette& palette);

private:
    std::vector<Pixel> pixels_;
    std::vector<std::uint32_t> raw_;     ///< The color numbers of the run lengths.
    std::vector<std::uint8_t> plane_;    ///< One color of the planar method.
};

/**
 * Change a color number of the server to a pixel.
 * @param value      The number.
 * @param colorBits  8, 15, 16, 24 or 32.
 * @param palette    The colors for 8 bits.
 */
inline Pixel toPixel(std::uint32_t value, int colorBits, const Palette& palette) {
    /** Make 8 bits from the lowest bits of a value. The brightest color stays the brightest. */
    const auto widen = [](std::uint32_t part, int bits) {
        part &= (1U << bits) - 1;
        return part << (8 - bits) | part >> (2 * bits - 8);
    };
    switch (colorBits) {
        case 8: return palette[value & 0xFF];
        case 15: return widen(value >> 10, 5) << 16 | widen(value >> 5, 5) << 8 | widen(value, 5);
        case 16: return widen(value >> 11, 5) << 16 | widen(value >> 5, 6) << 8 | widen(value, 5);
        default: return value & 0xFFFFFF;
    }
}

/**
 * Get the number of bytes of one pixel.
 * @param colorBits  8, 15, 16, 24 or 32.
 * @throws ProtocolError  The number of bits is not correct.
 */
int bytesPerPixel(int colorBits);

}  // namespace solidvnc::rdp
