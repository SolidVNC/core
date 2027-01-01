// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The NV12 format, which most H.264 functions use for pictures: one byte of
// brightness for each pixel, and then two color values for each 2 x 2 pixels.
#pragma once

#include <cstddef>
#include <cstdint>

#include "h264.h"
#include "solidvnc/base/framebuffer.h"

namespace solidvnc::video {

/**
 * The position of a picture in NV12 format.
 * @tparam Byte  std::uint8_t, or const std::uint8_t for a source.
 */
template <class Byte>
struct Nv12 {
    Byte* luma = nullptr;       ///< The brightness.
    Byte* chroma = nullptr;     ///< The color values.
    std::ptrdiff_t stride = 0;  ///< The number of bytes from one row of the brightness to the next.
    std::ptrdiff_t chromaStride = stride;  ///< The same number for the color values.
};

/**
 * Change a picture to NV12.
 * @param pixels  The first pixel.
 * @param stride  The number of pixels from one row to the next.
 * @param size    The size. The width and the height are even numbers.
 * @param colors  The rule for the colors.
 * @param out     The destination.
 */
void toNv12(const Pixel* pixels, std::ptrdiff_t stride, Size size, ColorRule colors, const Nv12<std::uint8_t>& out);

/**
 * Change a picture from NV12.
 * @param in      The source.
 * @param colors  The rule for the colors.
 * @param pixels  The first pixel of the destination.
 * @param stride  The number of pixels from one row to the next.
 * @param size    The part to change.
 */
void fromNv12(const Nv12<const std::uint8_t>& in, ColorRule colors, Pixel* pixels, std::ptrdiff_t stride, Size size);

}  // namespace solidvnc::video
