// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/geometry.h"

namespace solidvnc::ica {

/**
 * Get a signed number from some bits of a value.
 * @param value  The value.
 * @param shift  The position of the lowest bit of the number.
 * @param bits   The number of bits, from 1 to 31.
 */
constexpr int signedBits(std::uint32_t value, int shift, int bits) {
    const std::uint32_t sign = 1U << (bits - 1);
    const std::uint32_t number = value >> shift & ((1U << bits) - 1);
    return static_cast<int>(number ^ sign) - static_cast<int>(sign);
}

/** Two numbers of 12 bits. The top two bits of each one are frequently flags. */
struct Pair {
    int first = 0;
    int second = 0;
};

/** Reads the numbers of the Thinwire picture format. They are little-endian. */
class WireReader {
public:
    /**
     * Make a reader.
     * @param source  The data of the picture channel.
     */
    explicit WireReader(InputStream& source) : bytes_(source, kCapacity) {}

    /** Read a byte. */
    std::uint8_t u8() { return bytes_.u8(); }

    /** Read a number of 16 bits. */
    std::uint16_t u16() { return static_cast<std::uint16_t>(number(2)); }

    /** Read a number of 24 bits. */
    std::uint32_t u24() { return number(3); }

    /** Read a number of 32 bits. */
    std::uint32_t u32() { return number(4); }

    /**
     * Read a number of 0 to 4 bytes.
     * @param count  The number of bytes.
     */
    std::uint32_t number(int count) {
        const std::uint8_t* data = bytes_.take(static_cast<std::size_t>(count));
        std::uint32_t value = 0;
        for (int i = 0; i < count; ++i) value |= std::uint32_t{data[i]} << (8 * i);
        return value;
    }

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
