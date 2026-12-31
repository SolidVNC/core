// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace solidvnc {

/** A source of bytes. */
class InputStream {
public:
    virtual ~InputStream() = default;

    /**
     * Read some bytes. Wait until there is a minimum of one byte.
     * @param out  The destination. It must not be empty.
     * @return The number of bytes, or 0 at the end of the stream.
     */
    virtual std::size_t readSome(std::span<std::uint8_t> out) = 0;
};

/** A destination for bytes. */
class OutputStream {
public:
    virtual ~OutputStream() = default;

    /**
     * Write all of the bytes.
     * @param data  The bytes to write.
     */
    virtual void write(std::span<const std::uint8_t> data) = 0;
};

/**
 * A connection in two directions, for example a TCP socket.
 *
 * One thread can read while a different thread writes.
 */
class Stream : public InputStream, public OutputStream {
public:
    /**
     * Stop the connection. A read or a write that waits in a different
     * thread then stops. Any thread can call this function.
     */
    virtual void shutdown() noexcept = 0;
};

}  // namespace solidvnc
