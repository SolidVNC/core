// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "canvas.h"

namespace solidvnc::ica {

/**
 * Change run-length data to its original form.
 * @param data   The compressed bytes.
 * @param limit  The maximum number of bytes of the result.
 * @throws ProtocolError  The data is not complete or the result is too long.
 */
std::vector<std::uint8_t> expandRuns(std::span<const std::uint8_t> data, std::size_t limit);

/**
 * Change packed pixels to their original form. Packed pixels use a small
 * color table, and frequent colors have fewer bits.
 * @param data    The packed bytes.
 * @param format  The format, from 1 to 4.
 * @param depth   The bits of each pixel in the result, 4 or 8.
 * @param count   The number of bytes of the result.
 * @throws ProtocolError  The format is not known or the data is not complete.
 */
std::vector<std::uint8_t> unpackPixels(std::span<const std::uint8_t> data, int format, int depth,
                                       std::size_t count);

/** The color number for each pixel value of a bitmap. */
using ColorMap = std::array<std::uint8_t, 256>;

/** Make the map that does not change a pixel value. */
ColorMap sameColors();

/** Make the map of the 16 standard colors to their positions in a palette of 256 colors. */
ColorMap standardColors();

/** A picture from the server, with 1, 4 or 8 bits for each pixel. */
struct Bitmap {
    Size size;
    int depth = 8;  ///< 1, 4 or 8.
    int skip = 0;   ///< The number of unused pixels at the start of each row.
    std::vector<std::uint8_t> data;

    /** Get the number of bytes in each row. */
    int rowBytes() const { return ((size.width + skip) * depth + 7) / 8; }

    /** Get the properties as one number, for the cache. */
    std::uint64_t tag() const;

    /**
     * Make a bitmap from the cache.
     * @param tag   The result of tag().
     * @param data  The pixels.
     */
    static Bitmap fromTag(std::uint64_t tag, std::vector<std::uint8_t> data);

    /**
     * Make a picture with one byte for each pixel.
     * @param colors  The colors.
     */
    Raster raster(const ColorMap& colors) const;
};

/**
 * Make a bitmap from a part of a picture.
 * @param raster  The picture.
 * @param depth   The bits for each pixel, 4 or 8.
 */
Bitmap packRaster(const Raster& raster, int depth);

}  // namespace solidvnc::ica
