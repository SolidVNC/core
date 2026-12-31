// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "solidvnc/base/stream.h"

namespace solidvnc {

/** Reads big-endian values from a stream through a buffer. */
class ByteReader {
public:
    static constexpr std::size_t kDefaultCapacity = 64 * 1024;

    /**
     * Make a reader.
     * @param source    The stream to read. It must exist longer than the reader.
     * @param capacity  The buffer size. It is also the limit for take().
     */
    explicit ByteReader(InputStream& source, std::size_t capacity = kDefaultCapacity);

    /**
     * Read from a different stream, for example when the encryption starts.
     * @param source  The new stream. It must exist longer than the reader.
     * @throws ProtocolError  The buffer has data from the old stream.
     */
    void setSource(InputStream& source);

    /**
     * Get bytes that are together in memory, and go to the next byte.
     * @param count  The number of bytes. It must not be more than capacity().
     * @return A pointer that is correct until the next call on this reader.
     */
    const std::uint8_t* take(std::size_t count) {
        if (end_ - begin_ < count) fill(count);
        const std::uint8_t* bytes = buffer_.data() + begin_;
        begin_ += count;
        return bytes;
    }

    /**
     * Get the bytes that are available now, and a minimum of one byte.
     * @param limit  The maximum number of bytes. It must not be 0.
     * @return A view that is correct until the next call on this reader.
     */
    std::span<const std::uint8_t> takeSome(std::size_t limit);

    /** Read one unsigned byte. */
    std::uint8_t u8() { return *take(1); }

    /** Read an unsigned 16-bit value. */
    std::uint16_t u16() {
        const std::uint8_t* p = take(2);
        return static_cast<std::uint16_t>(p[0] << 8 | p[1]);
    }

    /** Read an unsigned 32-bit value. */
    std::uint32_t u32() {
        const std::uint8_t* p = take(4);
        return std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 |
               p[3];
    }

    /** Read a signed 32-bit value. */
    std::int32_t s32() { return static_cast<std::int32_t>(u32()); }

    /**
     * Fill a buffer. Large reads do not go through the internal buffer.
     * @param out  The destination.
     */
    void read(std::span<std::uint8_t> out);

    /**
     * Ignore bytes.
     * @param count  The number of bytes.
     */
    void skip(std::uint64_t count);

    /**
     * Read a string of a known length.
     * @param length  The number of bytes.
     * @param limit   The maximum permitted length.
     * @param what    The name of the item, for the error message.
     */
    std::string string(std::uint32_t length, std::uint32_t limit, const char* what);

    /** Get the number of bytes that are in the buffer now. */
    std::size_t buffered() const noexcept { return end_ - begin_; }

    /** Get the maximum number of bytes for one call of take(). */
    std::size_t capacity() const noexcept { return buffer_.size(); }

private:
    /**
     * Read from the source until the buffer has sufficient bytes.
     * @param count  The number of bytes that the buffer must have.
     */
    void fill(std::size_t count);

    InputStream* source_;
    std::vector<std::uint8_t> buffer_;
    std::size_t begin_ = 0;
    std::size_t end_ = 0;
};

}  // namespace solidvnc
