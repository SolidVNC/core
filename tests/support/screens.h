// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>

#include "solidvnc/base/framebuffer.h"

namespace solidvnc::test {

/** A random number source that gives the same numbers on all systems. */
class Random {
public:
    /**
     * Start a sequence.
     * @param seed  The start value.
     */
    explicit Random(std::uint32_t seed) : state_(seed * 2654435769U + 1) {}

    /** Get the next 32-bit number (xorshift). */
    std::uint32_t next() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return state_;
    }

    /**
     * Get a number from 0 to limit - 1.
     * @param limit  The limit.
     */
    int below(int limit) { return static_cast<int>(next() % static_cast<std::uint32_t>(limit)); }

private:
    std::uint32_t state_;
};

/**
 * Draw an editor window: a sidebar, a title and lines of false text.
 * @param size       The size of the picture.
 * @param firstLine  The number of the first line. Change it to scroll.
 */
Framebuffer textScreen(Size size, int firstLine = 0);

/**
 * Draw a picture with smooth colors and noise, as in a photo.
 * @param size  The size of the picture.
 * @param seed  The start value of the noise.
 */
Framebuffer photoScreen(Size size, std::uint32_t seed = 1);

/**
 * Draw a gradient without noise.
 * @param size  The size of the picture.
 */
Framebuffer gradientScreen(Size size);

/**
 * Draw random rectangles in a small number of colors.
 * @param size    The size of the picture.
 * @param colors  The number of colors.
 * @param seed    The start value of the random numbers.
 */
Framebuffer blockScreen(Size size, int colors, std::uint32_t seed);

/**
 * Tell if two pictures are the same.
 * @param a  The first picture.
 * @param b  The second picture.
 */
bool samePicture(const Framebuffer& a, const Framebuffer& b);

/**
 * Calculate a check value of a picture (FNV-1a on the RGB bytes).
 * @param picture  The picture.
 */
std::uint64_t checksum(const Framebuffer& picture);

}  // namespace solidvnc::test
