// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <algorithm>
#include <cstdint>

namespace solidvnc {

/** A width and a height in pixels. */
struct Size {
    int width = 0;
    int height = 0;

    bool operator==(const Size&) const = default;

    /** Get the number of pixels. */
    std::uint64_t area() const noexcept {
        return static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
    }
};

/** A position in pixels. */
struct Point {
    int x = 0;
    int y = 0;

    bool operator==(const Point&) const = default;
};

/** A rectangle in pixels. */
struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    bool operator==(const Rect&) const = default;

    /** Tell if the rectangle has no pixels. */
    bool empty() const noexcept { return width <= 0 || height <= 0; }

    /**
     * Tell if the rectangle is fully in an area that starts at 0, 0.
     * @param area  The size of the area.
     */
    bool fitsIn(Size area) const noexcept {
        return x >= 0 && y >= 0 && width >= 0 && height >= 0 && width <= area.width - x &&
               height <= area.height - y;
    }

    /**
     * Get the part that is also in a different rectangle. It can be empty.
     * @param other  The other rectangle.
     */
    Rect intersect(const Rect& other) const noexcept {
        const int left = std::max(x, other.x);
        const int top = std::max(y, other.y);
        return {left, top, std::min(x + width, other.x + other.width) - left,
                std::min(y + height, other.y + other.height) - top};
    }
};

}  // namespace solidvnc
