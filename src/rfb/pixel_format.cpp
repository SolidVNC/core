// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "pixel_format.h"

#include <bit>
#include <type_traits>

#include "messages.h"
#include "solidvnc/base/error.h"

namespace solidvnc::rfb {
namespace {

/**
 * Make the byte sequence of a pixel.
 * @param count      The number of bytes.
 * @param first      The position of the lowest bit that the bytes contain.
 * @param bigEndian  True if the highest byte is the first one.
 */
PixelBytes makeBytes(int count, int first, bool bigEndian) {
    PixelBytes bytes{count, {}};
    for (int i = 0; i < 4; ++i) {
        const int position = bigEndian ? count - 1 - i : i;
        if (i < count) {
            bytes.shifts[static_cast<std::size_t>(i)] =
                static_cast<std::uint8_t>(first + position * 8);
        }
    }
    return bytes;
}

}  // namespace

std::uint8_t* PixelBytes::store(std::span<const std::uint32_t> pixels, std::uint8_t* out) const {
    // The compiler makes quick code for a number of bytes that it knows.
    const auto copy = [&](auto size) {
        const auto shift = shifts;
        for (const std::uint32_t pixel : pixels) {
            for (int i = 0; i < size(); ++i) {
                out[i] = static_cast<std::uint8_t>(pixel >> shift[static_cast<std::size_t>(i)]);
            }
            out += size();
        }
    };
    switch (count) {
        case 1: copy(std::integral_constant<int, 1>()); break;
        case 2: copy(std::integral_constant<int, 2>()); break;
        case 3: copy(std::integral_constant<int, 3>()); break;
        default: copy(std::integral_constant<int, 4>()); break;
    }
    return out;
}

PixelFormat PixelFormat::read(ByteReader& reader) {
    PixelFormat format;
    format.bits_ = reader.u8();
    format.depth_ = reader.u8();
    format.bigEndian_ = reader.u8() != 0;
    format.colorMap_ = reader.u8() == 0;
    for (Part* part : {&format.red_, &format.green_, &format.blue_}) part->max = reader.u16();
    for (Part* part : {&format.red_, &format.green_, &format.blue_}) part->shift = reader.u8();
    reader.skip(3);

    if (format.bits_ != 8 && format.bits_ != 16 && format.bits_ != 32) {
        throw ProtocolError("The client asked for a pixel size that is not correct.");
    }
    if (format.colorMap_) {
        if (format.bits_ != 8) throw UnsupportedError("The client asked for a large color map.");
        format.red_ = {7, 5};
        format.green_ = {7, 2};
        format.blue_ = {3, 0};
    }
    for (const Part& part : {format.red_, format.green_, format.blue_}) {
        const int width = std::bit_width(static_cast<unsigned>(part.max));
        if (part.max == 0 || part.max != (1 << width) - 1 || part.shift + width > format.bits_) {
            throw ProtocolError("The client asked for a color that is not correct.");
        }
    }
    format.update();
    return format;
}

void PixelFormat::write(ByteWriter& out) const {
    out.u8(static_cast<std::uint8_t>(bits_)).u8(static_cast<std::uint8_t>(depth_));
    out.u8(bigEndian_ ? 1 : 0).u8(colorMap_ ? 0 : 1);
    for (const Part& part : {red_, green_, blue_}) out.u16(static_cast<std::uint16_t>(part.max));
    for (const Part& part : {red_, green_, blue_}) out.u8(static_cast<std::uint8_t>(part.shift));
    out.pad(3);
}

void PixelFormat::writeColorMap(ByteWriter& out) const {
    out.u8(kColorMap).pad(1).u16(0).u16(256);
    for (int color = 0; color < 256; ++color) {
        for (const Part& part : {red_, green_, blue_}) {
            const int value = color >> part.shift & part.max;
            out.u16(static_cast<std::uint16_t>(value * 0xFFFF / part.max));
        }
    }
}

void PixelFormat::convert(std::span<std::uint32_t> pixels) const {
    if (native_) return;
    for (std::uint32_t& pixel : pixels) {
        pixel = tables_[0][pixel >> 16 & 255] | tables_[1][pixel >> 8 & 255] |
                tables_[2][pixel & 255];
    }
}

void PixelFormat::update() {
    const Part parts[] = {red_, green_, blue_};
    native_ = bits_ == 32;
    std::uint32_t used = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto max = static_cast<std::uint32_t>(parts[i].max);
        native_ = native_ && max == 255 && parts[i].shift == 16 - 8 * static_cast<int>(i);
        used |= max << parts[i].shift;
        for (std::uint32_t value = 0; value < 256; ++value) {
            tables_[i][value] = (value * max + 127) / 255 << parts[i].shift;
        }
    }

    full_ = makeBytes(bits_ / 8, 0, bigEndian_);
    compact_ = full_;
    tight_ = full_;
    if (bits_ != 32 || depth_ > 24 || colorMap_) return;
    // CPIXEL does not have the byte that the colors do not use.
    if (used < 1U << 24) {
        compact_ = makeBytes(3, 0, bigEndian_);
    } else if ((used & 0xFF) == 0) {
        compact_ = makeBytes(3, 8, bigEndian_);
    }
    // TPIXEL is always red, green and blue.
    if (depth_ == 24 && red_.max == 255 && green_.max == 255 && blue_.max == 255) {
        tight_.count = 3;
        for (std::size_t i = 0; i < 3; ++i) {
            tight_.shifts[i] = static_cast<std::uint8_t>(parts[i].shift);
        }
    }
}

}  // namespace solidvnc::rfb
