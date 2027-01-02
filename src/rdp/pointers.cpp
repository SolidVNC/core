// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "pointers.h"

namespace solidvnc::rdp {
namespace {

constexpr int kMaxSide = 384;  ///< The largest pointer of the protocol.
constexpr Pixel kOpaque = 0xFF000000;
constexpr Pixel kWhite = 0xFFFFFF;

/** Get one bit of a row. The highest bit of a byte is the first pixel. */
bool bitOf(const std::uint8_t* row, int x) { return (row[x / 8] >> (7 - x % 8) & 1) != 0; }

/**
 * Get the number of bytes in a row of a shape.
 * @param width  The number of pixels.
 * @param bits   The number of bits of a pixel.
 */
std::size_t rowBytes(int width, int bits) {
    return static_cast<std::size_t>((width * bits + 15) / 16 * 2);
}

/**
 * Read one color of a shape.
 * @param row      The row.
 * @param x        The column.
 * @param bits     The number of bits of a pixel.
 * @param palette  The colors for 8 bits.
 * @return The color. With 32 bits it has an alpha value.
 */
Pixel readPixel(const std::uint8_t* row, int x, int bits, const Palette& palette) {
    if (bits == 1) return bitOf(row, x) ? kWhite : 0;
    const int count = bytesPerPixel(bits);
    std::uint32_t value = 0;
    for (int i = count - 1; i >= 0; --i) value = value << 8 | row[x * count + i];
    return bits == 32 ? value : toPixel(value, bits, palette);
}

}  // namespace

const CursorImage& PointerCache::add(PduReader& in, Form form, const Palette& palette) {
    const int bits = form == Form::Color ? 24 : in.u16();
    const std::size_t index = in.u16();
    CursorImage shape;
    shape.hotspot = {in.u16(), 0};
    shape.hotspot.y = in.u16();
    shape.size = {in.u16(), 0};
    shape.size.height = in.u16();
    const std::size_t maskSize = form == Form::Large ? in.u32() : in.u16();
    const std::size_t colorSize = form == Form::Large ? in.u32() : in.u16();
    const ByteView colors = in.take(colorSize);
    const ByteView mask = in.take(maskSize);
    if (index >= shapes_.size() || shape.size.width > kMaxSide || shape.size.height > kMaxSide) {
        throw ProtocolError("The mouse pointer of the RDP server is not correct.");
    }
    if (bits != 1) static_cast<void>(bytesPerPixel(bits));  // Examines the value.

    const auto [width, height] = shape.size;
    const auto rows = static_cast<std::size_t>(height);
    const std::size_t colorStride = rowBytes(width, bits);
    const std::size_t maskStride = rowBytes(width, 1);
    // A shape with an alpha value for each pixel does not need a mask.
    const bool hasMask = !mask.empty() || bits != 32;
    if (colors.size() < colorStride * rows || (hasMask && mask.size() < maskStride * rows)) {
        throw ProtocolError("The mouse pointer of the RDP server is not correct.");
    }
    shape.pixels.reserve(static_cast<std::size_t>(shape.size.area()));
    for (int y = 0; y < height; ++y) {
        // Only the shapes with 1 bit start with the top row.
        const auto row = static_cast<std::size_t>(bits == 1 ? y : height - 1 - y);
        for (int x = 0; x < width; ++x) {
            const Pixel color = readPixel(colors.data() + row * colorStride, x, bits, palette);
            const bool masked = hasMask && bitOf(mask.data() + row * maskStride, x);
            Pixel result = color | kOpaque;
            if (bits == 32 && !masked) {
                result = color >> 31 ? result : 0;
            } else if (masked) {
                // These pixels invert the screen. We cannot do this, thus show a pattern.
                const bool inverts = (color & kWhite) != 0;
                result = !inverts ? 0 : (x + y) % 2 ? kOpaque | kWhite : kOpaque;
            }
            shape.pixels.push_back(result);
        }
    }
    if (shape.size.area() == 0) shape = {};
    shapes_[index] = std::move(shape);
    return shapes_[index];
}

const CursorImage& PointerCache::get(std::size_t index) const {
    if (index >= shapes_.size()) {
        throw ProtocolError("The mouse pointer of the RDP server is not correct.");
    }
    return shapes_[index];
}

}  // namespace solidvnc::rdp
