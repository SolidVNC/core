// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <span>

#include <zlib.h>

#include "solidvnc/base/byte_writer.h"

namespace solidvnc::rfb {

/** Compresses blocks to one zlib stream that continues from block to block. */
class DeflateWriter {
public:
    DeflateWriter() = default;
    ~DeflateWriter();
    DeflateWriter(const DeflateWriter&) = delete;
    DeflateWriter& operator=(const DeflateWriter&) = delete;

    /**
     * Compress one block. The other computer can decompress it fully,
     * before it gets the next block.
     * @param data   The block.
     * @param level  The zlib level, from 0 to 9. A high level is slow.
     * @param out    The destination.
     */
    void compress(std::span<const std::uint8_t> data, int level, ByteWriter& out);

private:
    z_stream zlib_{};
    int level_ = -1;  ///< -1 until the first block.
};

}  // namespace solidvnc::rfb
