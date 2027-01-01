// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/geometry.h"
#include "wire_numbers.h"

namespace solidvnc::ica {

/** Two numbers of 12 bits. The top two bits of each one are frequently flags. */
struct Pair {
    int first = 0;
    int second = 0;
};

/** Reads the numbers of the Thinwire picture format from the picture channel. */
class WireReader : public WireNumbers<WireReader> {
public:
    /**
     * Make a reader.
     * @param source  The data of the picture channel.
     */
    explicit WireReader(InputStream& source) : bytes_(source, kCapacity) {}

    /** Read two numbers of 12 bits. */
    Pair pair() {
        const std::uint32_t value = u24();
        return {static_cast<int>((value & 0xFF) | (value >> 12 & 0xF00)),
                static_cast<int>((value >> 8 & 0xFF) | (value >> 8 & 0xF00))};
    }

    /**
     * Get bytes that are together in memory.
     * @param count  The number of bytes, not more than kCapacity.
     * @return The bytes. They are correct until the next read.
     */
    std::span<const std::uint8_t> take(std::size_t count) { return {bytes_.take(count), count}; }

    /**
     * Fill a buffer of any size.
     * @param out  The buffer.
     */
    void read(std::span<std::uint8_t> out) { bytes_.read(out); }

    /**
     * Ignore bytes.
     * @param count  The number of bytes.
     */
    void skip(std::size_t count) { bytes_.skip(count); }

private:
    static constexpr std::size_t kCapacity = 16 * 1024;

    ByteReader bytes_;
};

/** The size of a rectangle, with a code for the size that came before it. */
class SizeReader {
public:
    /**
     * Read a size.
     * @param reader  The source.
     * @param format  The format, from 0 to 7. 0 is the same size again.
     */
    Size read(WireReader& reader, int format);

private:
    Size last_;
};

/** A position with the format of the size that comes after it. */
struct ShortPosition {
    Point point;
    int sizeFormat = 0;
};

/**
 * Read a position of three bytes.
 * @param reader  The source.
 */
ShortPosition readShortPosition(WireReader& reader);

/**
 * Read the rectangles of a clip area. They are in rows from the top to the bottom.
 * @param reader  The source.
 */
std::vector<Rect> readClipArea(WireReader& reader);

}  // namespace solidvnc::ica
