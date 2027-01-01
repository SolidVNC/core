// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>
#include <span>

#include "pixel_format.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/geometry.h"
#include "zstd_codec.h"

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

/** The settings of the compression. */
struct Compression {
    int level = 2;                      ///< From 0 to 9. A high level is small and slow.
    int windowLog = kDefaultWindowLog;  ///< The zstd window, as a power of 2.
};

/** Writes the rectangles of one encoding. */
class Encoder {
public:
    virtual ~Encoder() = default;

    /** Get the encoding number. */
    virtual std::int32_t encoding() const noexcept = 0;

    /** Get the largest rectangle that the encoder permits. */
    virtual Size maxBlock() const noexcept = 0;

    /**
     * Encode one rectangle, without its header.
     * @param block        The pixels. The size is from 1 x 1 to maxBlock().
     * @param format       The pixel format of the client.
     * @param compression  The settings. They can change from block to block.
     * @param out          The destination.
     */
    virtual void encode(const PixelBlock& block, const PixelFormat& format,
                        const Compression& compression, ByteWriter& out) = 0;
};

/**
 * Make an encoder.
 * @param encoding  The encoding number.
 * @return The encoder, or null if there is none for this number.
 */
std::unique_ptr<Encoder> makeEncoder(std::int32_t encoding);

}  // namespace solidvnc::rfb
