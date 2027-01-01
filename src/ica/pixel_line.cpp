// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "pixel_line.h"

#include <algorithm>
#include <cstdlib>

namespace solidvnc::ica {
namespace {

/**
 * Divide, and round to the lower number.
 * @param value    The value.
 * @param divisor  The divisor. It must be larger than 0.
 */
constexpr std::int64_t floorDivide(std::int64_t value, std::int64_t divisor) {
    const std::int64_t result = value / divisor;
    return value % divisor < 0 ? result - 1 : result;
}

/**
 * Divide, and round to the higher number.
 * @param value    The value.
 * @param divisor  The divisor. It must be larger than 0.
 */
constexpr std::int64_t ceilDivide(std::int64_t value, std::int64_t divisor) {
    return -floorDivide(-value, divisor);
}

}  // namespace

PixelLine::PixelLine(Point start, Point end)
    : steep_(std::abs(end.y - start.y) > std::abs(end.x - start.x)),
      majorStart_(steep_ ? start.y : start.x),
      minorStart_(steep_ ? start.x : start.y) {
    const int majorEnd = steep_ ? end.y : end.x;
    const int minorEnd = steep_ ? end.x : end.y;
    direction_ = majorEnd > majorStart_ ? 1 : -1;
    length_ = std::abs(majorEnd - majorStart_);
    slope_ = std::int64_t{minorEnd - minorStart_} * direction_;
    const auto pixelOf = [&](int value) {
        return static_cast<int>(direction_ > 0 ? ceilDivide(value, kPixelSteps)
                                               : floorDivide(value, kPixelSteps));
    };
    first_ = pixelOf(majorStart_);
    count_ = std::max(0, (pixelOf(majorEnd) - first_) * direction_);
}

Point PixelLine::at(int index) const {
    const int major = first_ + index * direction_;
    // Round to the nearest pixel. Use the lower one if the distances are the same.
    const std::int64_t value = std::int64_t{minorStart_} * length_ +
                               slope_ * (std::int64_t{major} * kPixelSteps - majorStart_);
    const int minor = static_cast<int>(ceilDivide(2 * value - std::int64_t{kPixelSteps} * length_,
                                                  std::int64_t{2} * kPixelSteps * length_));
    return steep_ ? Point{minor, major} : Point{major, minor};
}

PixelLine::Range PixelLine::within(const Rect& area) const {
    const int low = steep_ ? area.y : area.x;
    const int high = low + (steep_ ? area.height : area.width) - 1;
    const int first = direction_ > 0 ? low - first_ : first_ - high;
    return {std::clamp(first, 0, count_), std::clamp(first + high - low + 1, 0, count_)};
}

Rect PixelLine::bounds() const {
    if (count_ == 0) return {};
    const Point a = at(0);
    const Point b = at(count_ - 1);
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::abs(a.x - b.x) + 1,
            std::abs(a.y - b.y) + 1};
}

}  // namespace solidvnc::ica
