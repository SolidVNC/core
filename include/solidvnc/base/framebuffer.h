// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <vector>

#include "solidvnc/base/geometry.h"

namespace solidvnc {

/** A pixel with the value 0x00RRGGBB. The top byte is always zero. */
using Pixel = std::uint32_t;

/**
 * The local picture of the remote screen.
 *
 * The rows are together in memory, from the top to the bottom, with no
 * padding. The functions do not check the limits of a rectangle. The caller
 * must check them with Rect::fitsIn().
 */
class Framebuffer {
public:
    /** Get the size of the picture. */
    Size size() const noexcept { return size_; }

    /**
     * Change the size. The pixels that are in the two sizes do not change.
     * The new pixels are black.
     * @param size  The new size.
     */
    void resize(Size size);

    /**
     * Get the first pixel of a row.
     * @param y  The row.
     */
    Pixel* row(int y) noexcept { return pixels_.data() + offset(0, y); }

    /**
     * Get the first pixel of a row.
     * @param y  The row.
     */
    const Pixel* row(int y) const noexcept { return pixels_.data() + offset(0, y); }

    /**
     * Fill a rectangle with one color.
     * @param area   The rectangle.
     * @param color  The color.
     */
    void fill(const Rect& area, Pixel color) noexcept;

    /**
     * Copy a rectangle to a different position. The two areas can overlap.
     * @param target  The destination rectangle.
     * @param source  The top left corner of the source.
     */
    void copy(const Rect& target, Point source) noexcept;

private:
    /**
     * Get the index of a pixel.
     * @param x  The column.
     * @param y  The row.
     */
    std::size_t offset(int x, int y) const noexcept {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(size_.width) +
               static_cast<std::size_t>(x);
    }

    Size size_;
    std::vector<Pixel> pixels_;
};

}  // namespace solidvnc
