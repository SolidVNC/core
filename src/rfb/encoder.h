// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>
#include <span>

#include "pixel_format.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/geometry.h"

namespace solidvnc::rfb {

/** A small copy of the picture, with pixel values in the format of the client. */
struct PixelBlock {
    std::span<const std::uint32_t> pixels;  ///< The rows, with no padding between them.
    int width = 0;
    int height = 0;

    /**
     * Get a part of a row.
     * @param x      The first column.
     * @param y      The row.
     * @param count  The number of pixels.
     */
    std::span<const std::uint32_t> row(int x, int y, int count) const {
        return pixels.subspan(static_cast<std::size_t>(y * width + x),
                              static_cast<std::size_t>(count));
    }
};

/** Writes the rectangles of one encoding. */
class Encoder {
public:
    static constexpr int kDefaultLevel = 2;

    virtual ~Encoder() = default;

    /** Get the encoding number. */
    virtual std::int32_t encoding() const noexcept = 0;

    /** Get the largest rectangle that the encoder permits. */
    virtual Size maxBlock() const noexcept = 0;

    /**
     * Encode one rectangle, without its header.
     * @param block   The pixels. The size is from 1 x 1 to maxBlock().
     * @param format  The pixel format of the client.
     * @param level   The zlib level, from 0 to 9.
     * @param out     The destination.
     */
    virtual void encode(const PixelBlock& block, const PixelFormat& format, int level,
                        ByteWriter& out) = 0;
};

/**
 * Make an encoder.
 * @param encoding  The encoding number.
 * @return The encoder, or null if there is none for this number.
 */
std::unique_ptr<Encoder> makeEncoder(std::int32_t encoding);

}  // namespace solidvnc::rfb
