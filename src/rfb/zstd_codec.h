// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The two directions of zstd. Each of them keeps a part of the data before, the
// "window". A larger window finds more repeated data, and uses more memory.
#pragma once

#include <cstdint>
#include <memory>
#include <span>

#include "expanding_reader.h"
#include "solidvnc/base/byte_writer.h"

struct ZSTD_CCtx_s;

namespace solidvnc::rfb {

inline constexpr int kMinWindowLog = 17;      ///< 128 KB. A smaller window is not useful.
inline constexpr int kMaxWindowLog = 27;      ///< 128 MB.
inline constexpr int kDefaultWindowLog = 20;  ///< 1 MB.

/**
 * Get the largest window for an amount of memory. A session has two windows.
 * @param memory  The number of bytes for the two windows.
 * @return The size as a power of 2, or 0 if the memory is not sufficient.
 */
int windowLogFor(std::uint64_t memory);

/**
 * Make an expander for zstd data.
 * @param windowLog  The largest window to accept, as a power of 2.
 */
std::unique_ptr<Expander> makeZstdExpander(int windowLog);

/** Compresses blocks to one zstd stream that continues from block to block. */
class ZstdWriter {
public:
    ZstdWriter() = default;
    ~ZstdWriter();
    ZstdWriter(const ZstdWriter&) = delete;
    ZstdWriter& operator=(const ZstdWriter&) = delete;

    /**
     * Compress one block. The other computer can decompress it fully,
     * before it gets the next block.
     * @param data       The block.
     * @param level      The zstd level, from 1 to 22. A high level is slow.
     * @param windowLog  The window, as a power of 2.
     * @param out        The destination.
     */
    void compress(std::span<const std::uint8_t> data, int level, int windowLog, ByteWriter& out);

    /**
     * End the stream. The next block starts a new one.
     * @param out  The destination.
     */
    void finish(ByteWriter& out);

private:
    /**
     * Give data to zstd until it wrote all of its output.
     * @param data  The data.
     * @param last  True to end the frame, or false to end only the block.
     * @param out   The destination.
     */
    void write(std::span<const std::uint8_t> data, bool last, ByteWriter& out);

    ZSTD_CCtx_s* zstd_ = nullptr;
    int level_ = 0;
    int windowLog_ = 0;
};

}  // namespace solidvnc::rfb
