// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>
#include <span>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/framebuffer.h"

/**
 * The pixel formats on the network.
 *
 * The client always asks for 32-bit pixels, little-endian, 0x00RRGGBB.
 */
namespace solidvnc::rfb {

inline constexpr Pixel kColorMask = 0x00FFFFFF;

/** A full pixel (PIXEL in the RFC): blue, green, red and one byte without data. */
struct FullPixel {
    static constexpr int kSize = 4;

    /**
     * Read a pixel.
     * @param p  The first byte.
     */
    static Pixel load(const std::uint8_t* p) {
        return Pixel{p[0]} | Pixel{p[1]} << 8 | Pixel{p[2]} << 16;
    }
};

/** A compressed pixel (CPIXEL in the RFC): blue, green and red. */
struct CompactPixel {
    static constexpr int kSize = 3;

    /**
     * Read a pixel.
     * @param p  The first byte.
     */
    static Pixel load(const std::uint8_t* p) { return FullPixel::load(p); }
};

/** A pixel of the Tight encoding (TPIXEL): red, green and blue. */
struct TightPixel {
    static constexpr int kSize = 3;

    /**
     * Read a pixel.
     * @param p  The first byte.
     */
    static Pixel load(const std::uint8_t* p) {
        return Pixel{p[0]} << 16 | Pixel{p[1]} << 8 | Pixel{p[2]};
    }
};

/**
 * Read one pixel.
 * @tparam Format  The pixel format on the network.
 * @param reader  The source.
 */
template <class Format>
Pixel readPixel(ByteReader& reader) {
    return Format::load(reader.take(Format::kSize));
}

/**
 * Read a row of pixels.
 * @tparam Format  The pixel format on the network.
 * @param reader  The source.
 * @param out     The destination.
 */
template <class Format>
void readPixels(ByteReader& reader, std::span<Pixel> out) {
    const std::size_t chunk = reader.capacity() / Format::kSize;
    while (!out.empty()) {
        const std::size_t count = std::min(chunk, out.size());
        const std::uint8_t* p = reader.take(count * Format::kSize);
        for (std::size_t i = 0; i < count; ++i) out[i] = Format::load(p + i * Format::kSize);
        out = out.subspan(count);
    }
}

/**
 * Read a row of full pixels directly into the picture.
 * @param reader  The source.
 * @param out     The destination.
 */
template <>
inline void readPixels<FullPixel>(ByteReader& reader, std::span<Pixel> out) {
    reader.read({reinterpret_cast<std::uint8_t*>(out.data()), out.size_bytes()});
    for (Pixel& pixel : out) {
        if constexpr (std::endian::native == std::endian::big) {
            pixel = FullPixel::load(reinterpret_cast<const std::uint8_t*>(&pixel));
        } else {
            pixel &= kColorMask;
        }
    }
}

/**
 * Get a row of a rectangle in the picture.
 * @param picture  The picture.
 * @param area     The rectangle.
 * @param y        The row, from the top of the rectangle.
 */
inline std::span<Pixel> rowOf(Framebuffer& picture, const Rect& area, int y) {
    return {picture.row(area.y + y) + area.x, static_cast<std::size_t>(area.width)};
}

}  // namespace solidvnc::rfb
