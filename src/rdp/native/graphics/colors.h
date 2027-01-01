// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The colors that NSCodec and the planar method share.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "solidvnc/base/framebuffer.h"

namespace solidvnc::rdp {

/** A brightness and two color differences for each pixel (MS-RDPNSC 3.1.8.1.5). */
struct ColorPlanes {
    const std::uint8_t* bright = nullptr;
    const std::uint8_t* orange = nullptr;
    const std::uint8_t* green = nullptr;
    int brightStride = 0;
    int colorStride = 0;
    int lostBits = 1;     ///< The number of bits that the differences lost, and 1.
    bool halved = false;  ///< True if four pixels share their color differences.
    bool swapped = false; ///< True if the server exchanged red and blue.
};

/**
 * Make pixels from a brightness and two color differences.
 * @param planes  The values.
 * @param size    The size of the picture.
 * @param pixels  Receives the pixels.
 */
inline void mixColors(const ColorPlanes& planes, Size size, std::vector<Pixel>& pixels) {
    /** Get a color difference with all of its bits. */
    const auto widen = [&](std::uint8_t value) {
        return static_cast<int>(static_cast<std::int8_t>(value << (planes.lostBits - 1)));
    };
    /** Keep a color in its range. */
    const auto limit = [](int value) { return static_cast<Pixel>(std::clamp(value, 0, 255)); };
    const int half = planes.halved ? 1 : 0;
    Pixel* out = pixels.data();
    for (int y = 0; y < size.height; ++y) {
        const std::uint8_t* const bright = planes.bright + std::ptrdiff_t{y} * planes.brightStride;
        const std::ptrdiff_t row = std::ptrdiff_t{y >> half} * planes.colorStride;
        for (int x = 0; x < size.width; ++x) {
            const int difference = widen(planes.orange[row + (x >> half)]);
            const int orange = planes.swapped ? -difference : difference;
            const int green = widen(planes.green[row + (x >> half)]);
            const int base = bright[x] - green;
            *out++ = limit(base + orange) << 16 | limit(bright[x] + green) << 8 | limit(base - orange);
        }
    }
}

}  // namespace solidvnc::rdp
