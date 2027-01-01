// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <limits>
#include <vector>

#include "solidvnc/base/geometry.h"

namespace solidvnc::rfb {

/**
 * Joins the areas that changed.
 *
 * The map has one cell for each 64 x 64 pixels, and each cell keeps the
 * smallest rectangle with its changes. Thus the memory and the work have a
 * limit, also when a client is slow and there are many changes.
 */
class DamageMap {
public:
    static constexpr int kCell = 64;

    /**
     * Set the size of the picture. The full picture is then damaged.
     * @param size  The size.
     */
    void resize(Size size);

    /**
     * Set the size of the picture, without damage.
     * @param size  The size.
     */
    void clear(Size size);

    /** Get the size of the picture. */
    Size size() const noexcept { return size_; }

    /**
     * Add an area.
     * @param area  The area. The function ignores the parts out of the picture.
     */
    void add(const Rect& area);

    /** Tell if there is no damage. */
    bool empty() const noexcept { return count_ == 0; }

    /**
     * Get the damage as rectangles that do not overlap, and remove it from the map.
     * @param limit  The maximum number of cells. The other cells stay in the map.
     */
    std::vector<Rect> take(int limit = std::numeric_limits<int>::max());

private:
    Size size_;
    int columns_ = 0;
    std::vector<Rect> cells_;  ///< The damage in each cell. The position is in the picture.
    int count_ = 0;            ///< The number of cells with damage.
};

}  // namespace solidvnc::rfb
