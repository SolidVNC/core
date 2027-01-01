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
 * @param mask     The bits that a pixel has.
 * @param target   The destination row.
 */
template <class Value>
void combineRow(RasterOp op, int count, const Value* pattern, const Value* source, Value mask,
                Value* target) {
    using Bits = std::uint32_t;
    // Each entry has all bits set if the operation gives 1 for this combination of bits.
    Bits result[8];
    for (int i = 0; i < 8; ++i) result[i] = op.code() >> i & 1 ? ~Bits{0} : Bits{0};
    // Select between two results with the bits of an operand.
    const auto select = [](Bits bits, Bits zero, Bits one) {
        return (zero & ~bits) | (one & bits);
    };
    for (int i = 0; i < count; ++i) {
        const Bits d = target[i];
        const Bits noPattern = select(source[i], select(d, result[0], result[1]),
                                          select(d, result[2], result[3]));
        const Bits withPattern = select(source[i], select(d, result[4], result[5]),
                                            select(d, result[6], result[7]));
        target[i] = static_cast<Value>(select(pattern[i], noPattern, withPattern) & mask);
    }
}

/**
 * Get the position in a tile for a position on the screen.
 * @param distance  The distance from the origin of the tile.
 * @param length    The length of the tile.
 */
int wrap(int distance, int length) {
    const int rest = distance % length;
    return rest < 0 ? rest + length : rest;
}

}  // namespace

template <class Value>
void BasicCanvas<Value>::damage(const Rect& changed) {
    const Rect area = changed.intersect(screen());
    if (area.empty()) return;
    if (damage_.size() == kMaxDamage) {
        Rect all = damage_.front();
        for (const Rect& part : damage_) all = unite(all, part);
        damage_.assign(1, all);
    }
    damage_.push_back(area);
}

template <class Value>
void BasicCanvas<Value>::tileRow(const Brush& brush, const Rect& area, int y) {
    const Size tile = brush.tile.size();
    const Value* colors = brush.tile.row(wrap(y - brush.origin.y, tile.height));
    if (tile.width == 1) {
        std::fill(patternRow_.begin(), patternRow_.end(), colors[0]);
        return;
    }
    int from = wrap(area.x - brush.origin.x, tile.width);
    for (Value& pixel : patternRow_) {
        pixel = colors[from];
        if (++from == tile.width) from = 0;
    }
}

template <class Value>
void BasicCanvas<Value>::draw(const Rect& target, RasterOp op, const Brush* brush, const Raster* source,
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
        if (op.usesPattern()) tileRow(*brush, area, y);
        Value* out = row(y) + area.x;
        // An operand that the operation does not use can have all values.
        const Value* in =
            op.usesSource() ? source->row(y + shift.y) + area.x + shift.x : patternRow_.data();
        if (op.code() == kCopySource.code()) {
            std::memmove(out, in, width * sizeof(Value));
        } else if (op.code() == kCopyPattern.code()) {
            std::memcpy(out, patternRow_.data(), width * sizeof(Value));
        } else {
            combineRow(op, area.width, patternRow_.data(), in, colorMask_, out);
        }
    }
    damage(area);
}

template <class Value>
void BasicCanvas<Value>::copy(std::span<const Rect> targets, Point distance, RasterOp op,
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

template <class Value>
void BasicCanvas<Value>::stencil(const Rect& target, const Rect& clip, std::span<const std::uint8_t> mask,
                     Value color) {
    const Rect area = target.intersect(clip).intersect(screen());
    if (area.empty()) return;
    const std::size_t stride = (static_cast<std::size_t>(target.width) + 7) / 8;
    for (int y = area.y; y < area.y + area.height; ++y) {
        const std::uint8_t* bits = mask.data() + static_cast<std::size_t>(y - target.y) * stride;
        Value* out = row(y);
        for (int x = area.x; x < area.x + area.width; ++x) {
            const int bit = x - target.x;
            if (bits[bit / 8] >> (7 - bit % 8) & 1) out[x] = color;
        }
    }
    damage(area);
}

template <class Value>
BasicRaster<Value> BasicCanvas<Value>::grab(const Rect& area) const {
    Raster result({area.width, area.height});
    const Rect visible = area.intersect(screen());
    if (visible.empty()) return result;
    for (int y = visible.y; y < visible.y + visible.height; ++y) {
        std::copy_n(row(y) + visible.x, visible.width,
                    result.row(y - area.y) + (visible.x - area.x));
    }
    return result;
}

template class BasicCanvas<std::uint8_t>;
template class BasicCanvas<Pixel>;

}  // namespace solidvnc::ica
