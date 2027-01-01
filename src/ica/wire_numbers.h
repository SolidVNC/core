// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>

#include "solidvnc/base/error.h"
#include "solidvnc/base/framebuffer.h"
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

/**
 * Change a color of 15 bits to a full color.
 * @param value  Five bits for each of red, green and blue.
 */
constexpr Pixel expandColor(std::uint32_t value) {
    const Pixel high = (value << 9 & 0xF80000) | (value << 6 & 0xF800) | (value << 3 & 0xF8);
    return high | (high >> 5 & 0x070707);
}

/**
 * Adds the numbers of the Thinwire format to a class that gives bytes.
 * @tparam Source  The class. It has a function take(count), which gives a
 *                 range of bytes.
 */
template <class Source>
class WireNumbers {
public:
    /** Read a byte. */
    std::uint8_t u8() { return *bytes(1); }

    /** Read a number of 16 bits. */
    std::uint16_t u16() { return static_cast<std::uint16_t>(number(2)); }

    /** Read a number of 24 bits. */
    std::uint32_t u24() { return number(3); }

    /** Read a number of 32 bits. */
    std::uint32_t u32() { return number(4); }

    /**
     * Read a little-endian number of 0 to 4 bytes.
     * @param count  The number of bytes.
     */
    std::uint32_t number(int count) {
        const std::uint8_t* data = bytes(count);
        std::uint32_t value = 0;
        for (int i = 0; i < count; ++i) value |= std::uint32_t{data[i]} << (8 * i);
        return value;
    }

    /** Read a number with 7 bits in each byte. The low bits are first. */
    std::uint32_t variable() {
        std::uint32_t value = 0;
        for (int shift = 0; shift < 32; shift += 7) {
            const std::uint8_t part = u8();
            value |= (part & 0x7FU) << shift;
            if (part < 0x80) return value;
        }
        throw ProtocolError("The server sent a number that is too large.");
    }

    /** Read the horizontal and the vertical distance to a position. */
    Point distance() {
        const std::uint32_t first = u8();
        const int small = signedBits(first, 0, 5);
        switch (first >> 5) {
            case 0: return {small, 0};
            case 1: return {0, small};
            case 2: return {small, signedBits(u8(), 0, 8)};
            case 3: return {signedBits(u8(), 0, 8), small};
            case 4:
            case 5: {
                const int y = signedBits(first << 8 | u8(), 0, 14);
                return {signedBits(reversed(2), 0, 16), y};
            }
            default: {
                const int y = signedBits(first << 24 | reversed(3), 0, 30);
                return checked({static_cast<int>(reversed(4)), y});
            }
        }
    }

    /** Read a position or a size. The numbers are not negative. */
    Point position() {
        const std::uint32_t first = u8();
        const std::uint32_t low = first & 0x3F;
        switch (first >> 6) {
            case 0: return {static_cast<int>(low & 7), static_cast<int>(low >> 3)};
            case 1: return {u8(), static_cast<int>(low)};
            case 2: {
                const std::uint32_t y = low << 8 | u8();
                return {static_cast<int>(reversed(2)), static_cast<int>(y)};
            }
            default: {
                const std::uint32_t y = low << 24 | reversed(3);
                return checked({static_cast<int>(reversed(4)), static_cast<int>(y)});
            }
        }
    }

    /** Read a width and a height. */
    Size size() {
        const Point corner = position();
        return {corner.x, corner.y};
    }

    /**
     * Make sure that calculations with a position cannot overflow.
     * @param point  The position.
     * @return The same position.
     * @throws ProtocolError  The position is too far from the screen.
     */
    static Point checked(Point point) {
        constexpr int kLimit = 1 << 24;
        if (point.x < -kLimit || point.x > kLimit || point.y < -kLimit || point.y > kLimit) {
            throw ProtocolError("The server sent a position that is not possible.");
        }
        return point;
    }

private:
    /**
     * Get bytes from the source.
     * @param count  The number of bytes.
     */
    const std::uint8_t* bytes(int count) {
        return static_cast<Source&>(*this).take(static_cast<std::size_t>(count)).data();
    }

    /**
     * Read a number with the high byte first.
     * @param count  The number of bytes, from 1 to 4.
     */
    std::uint32_t reversed(int count) {
        const std::uint8_t* data = bytes(count);
        std::uint32_t value = 0;
        for (int i = 0; i < count; ++i) value = value << 8 | data[i];
        return value;
    }
};

}  // namespace solidvnc::ica
