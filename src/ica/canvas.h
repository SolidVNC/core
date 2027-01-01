// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include "solidvnc/base/framebuffer.h"
#include "solidvnc/base/geometry.h"

namespace solidvnc::ica {

/**
 * A picture in memory. The rows are together, from the top.
 * @tparam Value  The type of a pixel: a color number, or a full color.
 */
template <class Value>
class BasicRaster {
public:
    /**
     * Make a picture. All of the pixels are 0.
     * @param size  The size.
     */
    explicit BasicRaster(Size size = {})
        : size_(size), pixels_(static_cast<std::size_t>(size.area())) {}

    /** Get the size. */
    Size size() const noexcept { return size_; }

    /** Get all of the pixels. */
    std::span<Value> pixels() noexcept { return pixels_; }

    /**
     * Get the first pixel of a row.
     * @param y  The row.
     */
    Value* row(int y) noexcept { return pixels_.data() + offset(y); }

    /**
     * Get the first pixel of a row.
     * @param y  The row.
     */
    const Value* row(int y) const noexcept { return pixels_.data() + offset(y); }

private:
    /**
     * Get the index of a row.
     * @param y  The row.
     */
    std::size_t offset(int y) const noexcept {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(size_.width);
    }

    Size size_;
    std::vector<Value> pixels_;
};

/** A picture with color numbers, for a screen that has a palette. */
using Raster = BasicRaster<std::uint8_t>;

/** A picture with full colors. */
using ColorRaster = BasicRaster<Pixel>;

/** A pattern that fills an area. It repeats in the two directions. */
template <class Value>
struct BasicBrush {
    BasicRaster<Value> tile{{1, 1}};
    Point origin;  ///< The screen position of the first pixel of a tile.

    /**
     * Make a brush of one color.
     * @param color  The color.
     */
    static BasicBrush solid(Value color) {
        BasicBrush brush;
        *brush.tile.row(0) = color;
        return brush;
    }
};

using Brush = BasicBrush<std::uint8_t>;
using ColorBrush = BasicBrush<Pixel>;

/**
 * A raster operation of Windows with three operands. The bits of the number
 * are the results for all of the combinations of a pattern bit, a source
 * bit and a destination bit.
 */
class RasterOp {
public:
    /**
     * Use an operation.
     * @param code  The high byte of a Windows ROP3 number.
     */
    explicit constexpr RasterOp(std::uint8_t code) : code_(code) {}

    /** Get the number. */
    constexpr std::uint8_t code() const { return code_; }

    /** Tell if the result uses the pattern. */
    constexpr bool usesPattern() const { return code_ >> 4 != (code_ & 0x0F); }

    /** Tell if the result uses the source. */
    constexpr bool usesSource() const { return ((code_ >> 2 ^ code_) & 0x33) != 0; }

    /**
     * Get the result for an operation that does not use a source.
     * @param pattern  The pattern bits.
     * @param target   The bits of the destination.
     */
    template <class Value>
    constexpr Value combine(std::type_identity_t<Value> pattern, Value target) const {
        std::uint32_t result = 0;
        const std::uint32_t p = pattern;
        const std::uint32_t t = target;
        if (code_ & 0x01) result |= ~p & ~t;
        if (code_ & 0x02) result |= ~p & t;
        if (code_ & 0x10) result |= p & ~t;
        if (code_ & 0x20) result |= p & t;
        return static_cast<Value>(result);
    }

private:
    std::uint8_t code_;
};

constexpr RasterOp kCopySource{0xCC};
constexpr RasterOp kCopyPattern{0xF0};

/**
 * Get the operation for a pen. Windows has 16 of them, for the color of the
 * pen and the color of the screen.
 * @param mix  The low four bits of the Windows ROP2 number, which is from 1 to 16.
 */
constexpr RasterOp penOperation(int mix) {
    const int code = (mix + 15) % 16;
    return RasterOp(static_cast<std::uint8_t>((code >> 2) * 0x50 | (code & 3) * 0x05));
}

/**
 * The remote screen, and the areas of it that changed.
 * @tparam Value  The type of a pixel.
 */
template <class Value>
class BasicCanvas : public BasicRaster<Value> {
public:
    using Raster = BasicRaster<Value>;
    using Brush = BasicBrush<Value>;
    using Raster::row;
    using Raster::size;

    /**
     * Make a black screen.
     * @param area    The size.
     * @param colors  The number of colors: 16, 256, or 1 << 24.
     */
    explicit BasicCanvas(Size area = {}, int colors = kMaxColors)
        : Raster(area), colorMask_(static_cast<Value>(colors - 1)) {}

    /**
     * Draw in an area. The parts that are not on the screen are ignored.
     * @param target  The area.
     * @param op      The operation.
     * @param brush   The pattern. It can be null if the operation does not use it.
     * @param source  The source picture. It can be null if the operation does not use it.
     * @param from    The point of the source for the top left corner of the area.
     */
    void draw(const Rect& target, RasterOp op, const Brush* brush,
              const Raster* source = nullptr, Point from = {});

    /**
     * Draw with a part of the screen as the source. The areas can overlap.
     * @param targets   The areas.
     * @param distance  The source position minus the target position.
     * @param op        The operation.
     * @param brush     The pattern, or null.
     */
    void copy(std::span<const Rect> targets, Point distance, RasterOp op, const Brush* brush);

    /**
     * Draw one pixel. A pixel that is not on the screen is ignored. Call
     * damage() after the last pixel.
     * @param point  The position.
     * @param op     The operation. It must not use a source.
     * @param color  The color number of the pattern.
     */
    void plot(Point point, RasterOp op, Value color) {
        if (point.x < 0 || point.y < 0 || point.x >= size().width || point.y >= size().height) {
            return;
        }
        Value& pixel = row(point.y)[point.x];
        pixel = op.combine(color, pixel) & colorMask_;
    }

    /**
     * Draw one color through a mask, for example a letter.
     * @param target  The area of the mask.
     * @param clip    The area that can change.
     * @param mask    One bit for each pixel. Each row starts with a new byte.
     * @param color   The color for the bits that are 1.
     */
    void stencil(const Rect& target, const Rect& clip, std::span<const std::uint8_t> mask,
                 Value color);

    /**
     * Tell that an area changed.
     * @param area  The area. The parts that are not on the screen are ignored.
     */
    void damage(const Rect& area);

    /**
     * Get a part of the screen. The pixels that are not on the screen are 0.
     * @param area  The area.
     */
    Raster grab(const Rect& area) const;

    /** Get the areas that changed after the last call of this function. */
    std::vector<Rect> takeDamage() { return std::exchange(damage_, {}); }

    /** Tell if an area changed. */
    bool damaged() const noexcept { return !damage_.empty(); }

    /** Tell that the full screen changed, for example because of new colors. */
    void damageAll() { damage_.assign(1, screen()); }

private:
    static constexpr int kMaxColors = 1 << (sizeof(Value) == 1 ? 8 : 24);

    /** Get the area of the screen. */
    Rect screen() const noexcept { return {0, 0, size().width, size().height}; }

    /**
     * Make one row of a pattern in patternRow_.
     * @param brush  The pattern.
     * @param area   The area on the screen.
     * @param y      The row on the screen.
     */
    void tileRow(const Brush& brush, const Rect& area, int y);

    Value colorMask_;
    std::vector<Rect> damage_;
    std::vector<Value> patternRow_;
};

/** A screen with a palette. */
using Canvas = BasicCanvas<std::uint8_t>;

/** A screen with full colors. */
using ColorCanvas = BasicCanvas<Pixel>;

extern template class BasicCanvas<std::uint8_t>;
extern template class BasicCanvas<Pixel>;

}  // namespace solidvnc::ica
