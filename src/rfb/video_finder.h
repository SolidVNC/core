// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "damage_map.h"
#include "solidvnc/base/geometry.h"

namespace solidvnc::rfb {

/**
 * Finds the part of a screen that plays video.
 *
 * The screen has cells of 64 x 64 pixels. A cell moves if it changes again and
 * again for half a second. The video is the largest group of cells that move,
 * if it is not small and if its cells have many colors. Thus typed text, a
 * cursor that blinks and a page that scrolls are not video.
 */
class VideoFinder {
public:
    using Clock = std::chrono::steady_clock;

    /** Tells if an area of one cell or less has many colors, as a photo. */
    using PhotoTest = std::function<bool(const Rect&)>;

    /**
     * Set the size of the picture, and forget all changes.
     * @param size  The size.
     */
    void resize(Size size);

    /**
     * Use the changes of one capture.
     * @param changes  The changed areas. Each area is in one cell.
     * @param now      The time of the capture.
     * @param isPhoto  Examines the new pixels.
     */
    void add(std::span<const Rect> changes, Clock::time_point now, const PhotoTest& isPhoto);

    /**
     * Get the area of the video. Its four sides are even numbers.
     * @param now  The time.
     */
    std::optional<Rect> area(Clock::time_point now) const;

private:
    /** The changes of one cell. */
    struct Cell {
        Clock::time_point first;  ///< The first change of the group of changes.
        Clock::time_point last;   ///< The last change.
        Clock::time_point since;  ///< The start of the time for the new bounds.
        Rect bounds;              ///< The pixels that changed in this time.
        Rect oldBounds;           ///< The pixels that changed in the time before.
        bool visited = false;     ///< For the search.
    };

    /** A group of cells that move. */
    struct Group {
        Rect bounds;
        int cells = 0;
        int photos = 0;
    };

    /**
     * Tell if a cell moves.
     * @param cell  The cell.
     * @param now   The time.
     */
    static bool moves(const Cell& cell, Clock::time_point now);

    /**
     * Get the largest group of cells that move.
     * @param now      The time.
     * @param isPhoto  Examines the pixels.
     */
    Group largestGroup(Clock::time_point now, const PhotoTest& isPhoto);

    /**
     * Get the area for a group, with even sides.
     * @param bounds  The pixels that change.
     */
    Rect align(const Rect& bounds) const;

    /**
     * Select the area of the video again.
     * @param now      The time.
     * @param isPhoto  Examines the pixels.
     */
    void select(Clock::time_point now, const PhotoTest& isPhoto);

    Size size_;
    int columns_ = 0;
    std::vector<Cell> cells_;
    std::vector<std::size_t> stack_;  ///< The cells that the search must examine.
    Clock::time_point selected_;      ///< The time of the last selection.
    Clock::time_point changed_;       ///< The time of the last change in the area.
    std::optional<Rect> area_;
    std::optional<Clock::time_point> larger_;  ///< The time when more than the area started to move.
    Rect used_;                       ///< The part of the area that changed since usedSince_.
    Clock::time_point usedSince_;
};

/**
 * Get the smallest rectangle that contains two rectangles.
 * @param a  The first rectangle. It can be empty.
 * @param b  The second rectangle. It is not empty.
 */
inline Rect join(const Rect& a, const Rect& b) {
    if (a.empty()) return b;
    const int left = std::min(a.x, b.x);
    const int top = std::min(a.y, b.y);
    return {left, top, std::max(a.x + a.width, b.x + b.width) - left,
            std::max(a.y + a.height, b.y + b.height) - top};
}

}  // namespace solidvnc::rfb
