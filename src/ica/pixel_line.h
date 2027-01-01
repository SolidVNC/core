// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>

#include "solidvnc/base/geometry.h"

namespace solidvnc::ica {

/** The points of a line have this number of steps in each pixel. */
constexpr int kPixelSteps = 16;

/**
 * The pixels of a line, in the same positions as in Windows. The pixel at
 * the end of the line is not a part of it.
 */
class PixelLine {
public:
    /**
     * Calculate a line.
     * @param start  The start point, in steps.
     * @param end    The end point, in steps.
     */
    PixelLine(Point start, Point end);

    /** Get the number of pixels. */
    int count() const { return count_; }

    /** Tell if the line is horizontal or vertical. Then bounds() has only pixels of the line. */
    bool straight() const { return slope_ == 0; }

    /**
     * Get the position of a pixel.
     * @param index  The number of the pixel, from 0.
     */
    Point at(int index) const;

    /** The numbers of some pixels. */
    struct Range {
        int first = 0;
        int last = 0;  ///< The number after the last pixel.
    };

    /**
     * Find the pixels that can be in an area. This makes a long line fast.
     * @param area  The area. It must not be empty.
     * @return All of the other pixels are not in the area.
     */
    Range within(const Rect& area) const;

    /** Get the smallest area that has all of the pixels. */
    Rect bounds() const;

private:
    // "Major" is the axis with one pixel for each step.
    bool steep_;
    int direction_ = 1;  ///< 1 or -1.
    int first_ = 0;      ///< The major position of the first pixel.
    int count_ = 0;
    int majorStart_;
    int minorStart_;
    int length_ = 0;
    std::int64_t slope_ = 0;
};

}  // namespace solidvnc::ica
