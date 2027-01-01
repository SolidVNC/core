// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "solidvnc/base/geometry.h"

namespace solidvnc::ica {

/** A picture with one color number in each byte. The rows are together, from the top. */
class Raster {
public:
    /**
     * Make a picture. All of the color numbers are 0.
     * @param size  The size.
     */
    explicit Raster(Size size = {})
        : size_(size), pixels_(static_cast<std::size_t>(size.area())) {}

    /** Get the size. */
    Size size() const noexcept { return size_; }

    /**
     * Get the first pixel of a row.
     * @param y  The row.
     */
    std::uint8_t* row(int y) noexcept { return pixels_.data() + offset(y); }

    /**
     * Get the first pixel of a row.
     * @param y  The row.
     */
    const std::uint8_t* row(int y) const noexcept { return pixels_.data() + offset(y); }

private:
    /**
     * Get the index of a row.
     * @param y  The row.
     */
    std::size_t offset(int y) const noexcept {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(size_.width);
    }

    Size size_;
    std::vector<std::uint8_t> pixels_;
};

/** A pattern of 8 by 8 pixels that fills an area. */
struct Brush {
    std::array<std::uint8_t, 64> colors{};  ///< The rows from the top.
    Point origin;                           ///< The screen position of the first pixel.

    /**
     * Make a brush of one color.
     * @param color  The color number.
     */
    static Brush solid(std::uint8_t color) {
        Brush brush;
        brush.colors.fill(color);
        return brush;
    }
};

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
    constexpr std::uint8_t combine(std::uint8_t pattern, std::uint8_t target) const {
        unsigned result = 0;
        if (code_ & 0x01) result |= ~pattern & ~target;
        if (code_ & 0x02) result |= ~pattern & target;
        if (code_ & 0x10) result |= pattern & ~target;
        if (code_ & 0x20) result |= pattern & target;
        return static_cast<std::uint8_t>(result);
    }

private:
    std::uint8_t code_;
};

constexpr RasterOp kCopySource{0xCC};
constexpr RasterOp kCopyPattern{0xF0};

/** The remote screen as color numbers, and the areas of it that changed. */
class Canvas : public Raster {
public:
    /**
     * Make a black screen.
     * @param size    The size.
     * @param colors  The number of colors: 16 or 256.
     */
    explicit Canvas(Size size = {}, int colors = 256)
        : Raster(size), colorMask_(static_cast<std::uint8_t>(colors - 1)) {}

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
    void plot(Point point, RasterOp op, std::uint8_t color) {
        if (point.x < 0 || point.y < 0 || point.x >= size().width || point.y >= size().height) {
            return;
        }
        std::uint8_t& pixel = row(point.y)[point.x];
        pixel = op.combine(color, pixel) & colorMask_;
    }

    /**
     * Draw one color through a mask, for example a letter.
     * @param target  The area of the mask.
     * @param clip    The area that can change.
     * @param mask    One bit for each pixel. Each row starts with a new byte.
     * @param color   The color number for the bits that are 1.
     */
    void stencil(const Rect& target, const Rect& clip, std::span<const std::uint8_t> mask,
                 std::uint8_t color);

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
    /** Get the area of the screen. */
    Rect screen() const noexcept { return {0, 0, size().width, size().height}; }

    std::uint8_t colorMask_;
    std::vector<Rect> damage_;
    std::vector<std::uint8_t> patternRow_;
};

}  // namespace solidvnc::ica
