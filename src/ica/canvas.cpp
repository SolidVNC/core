// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "canvas.h"

#include <algorithm>
#include <cstring>

namespace solidvnc::ica {
namespace {

/** If there are more areas, one area with all of them is faster. */
constexpr std::size_t kMaxDamage = 256;

/**
 * Get the smallest rectangle that has two rectangles in it.
 * @param a  The first rectangle.
 * @param b  The second rectangle.
 */
Rect unite(const Rect& a, const Rect& b) {
    const int left = std::min(a.x, b.x);
    const int top = std::min(a.y, b.y);
    return {left, top, std::max(a.x + a.width, b.x + b.width) - left,
            std::max(a.y + a.height, b.y + b.height) - top};
}

/**
 * Do a raster operation on one row. The loop has no branches, thus the
 * compiler can use vector instructions.
 * @param op       The operation.
 * @param count    The number of pixels.
 * @param pattern  The pattern row.
 * @param source   The source row.
 * @param mask     The bits that a color number has.
 * @param target   The destination row.
 */
void combineRow(RasterOp op, int count, const std::uint8_t* pattern, const std::uint8_t* source,
                std::uint8_t mask, std::uint8_t* target) {
    // Each entry is 0xFF if the operation gives 1 for this combination of bits.
    unsigned result[8];
    for (int i = 0; i < 8; ++i) result[i] = op.code() >> i & 1 ? 0xFFU : 0U;
    // Select between two results with the bits of an operand.
    const auto select = [](unsigned bits, unsigned zero, unsigned one) {
        return (zero & ~bits) | (one & bits);
    };
    for (int i = 0; i < count; ++i) {
        const unsigned d = target[i];
        const unsigned noPattern = select(source[i], select(d, result[0], result[1]),
                                          select(d, result[2], result[3]));
        const unsigned withPattern = select(source[i], select(d, result[4], result[5]),
                                            select(d, result[6], result[7]));
        target[i] = static_cast<std::uint8_t>(select(pattern[i], noPattern, withPattern) & mask);
    }
}

}  // namespace

void Canvas::damage(const Rect& changed) {
    const Rect area = changed.intersect(screen());
    if (area.empty()) return;
    if (damage_.size() == kMaxDamage) {
        Rect all = damage_.front();
        for (const Rect& part : damage_) all = unite(all, part);
        damage_.assign(1, all);
    }
    damage_.push_back(area);
}

void Canvas::draw(const Rect& target, RasterOp op, const Brush* brush, const Raster* source,
                  Point from) {
    Rect area = target.intersect(screen());
    const Point shift{from.x - target.x, from.y - target.y};
    if (op.usesSource()) {
        area = area.intersect({-shift.x, -shift.y, source->size().width, source->size().height});
    }
    if (area.empty()) return;

    const auto width = static_cast<std::size_t>(area.width);
    patternRow_.resize(width);
    for (int y = area.y; y < area.y + area.height; ++y) {
        if (op.usesPattern()) {
            const std::uint8_t* colors = brush->colors.data() + ((y - brush->origin.y) & 7) * 8;
            for (int x = 0; x < area.width; ++x) {
                patternRow_[static_cast<std::size_t>(x)] =
                    colors[(area.x + x - brush->origin.x) & 7];
            }
        }
        std::uint8_t* out = row(y) + area.x;
        // An operand that the operation does not use can have all values.
        const std::uint8_t* in =
            op.usesSource() ? source->row(y + shift.y) + area.x + shift.x : patternRow_.data();
        if (op.code() == kCopySource.code()) {
            std::memmove(out, in, width);
        } else if (op.code() == kCopyPattern.code()) {
            std::memcpy(out, patternRow_.data(), width);
        } else {
            combineRow(op, area.width, patternRow_.data(), in, colorMask_, out);
        }
    }
    damage(area);
}

void Canvas::copy(std::span<const Rect> targets, Point distance, RasterOp op,
                  const Brush* brush) {
    Rect all;
    for (const Rect& target : targets) {
        const Rect area = target.intersect(screen());
        if (!area.empty()) all = all.empty() ? area : unite(all, area);
    }
    if (all.empty()) return;
    // The copy makes sure that no target changes the source of a later one.
    const Raster source = grab({all.x + distance.x, all.y + distance.y, all.width, all.height});
    for (const Rect& target : targets) {
        const Rect area = target.intersect(screen());
        draw(area, op, brush, &source, {area.x - all.x, area.y - all.y});
    }
}

void Canvas::stencil(const Rect& target, const Rect& clip, std::span<const std::uint8_t> mask,
                     std::uint8_t color) {
    const Rect area = target.intersect(clip).intersect(screen());
    if (area.empty()) return;
    const std::size_t stride = (static_cast<std::size_t>(target.width) + 7) / 8;
    for (int y = area.y; y < area.y + area.height; ++y) {
        const std::uint8_t* bits = mask.data() + static_cast<std::size_t>(y - target.y) * stride;
        std::uint8_t* out = row(y);
        for (int x = area.x; x < area.x + area.width; ++x) {
            const int bit = x - target.x;
            if (bits[bit / 8] >> (7 - bit % 8) & 1) out[x] = color;
        }
    }
    damage(area);
}

Raster Canvas::grab(const Rect& area) const {
    Raster result({area.width, area.height});
    const Rect visible = area.intersect(screen());
    if (visible.empty()) return result;
    for (int y = visible.y; y < visible.y + visible.height; ++y) {
        std::copy_n(row(y) + visible.x, visible.width,
                    result.row(y - area.y) + (visible.x - area.x));
    }
    return result;
}

}  // namespace solidvnc::ica
