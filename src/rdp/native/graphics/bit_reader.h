// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <bit>
#include <cstdint>

#include "../pdu.h"

namespace solidvnc::rdp {

/**
 * Reads bits. The highest bit of each byte comes first. After the last bit of
 * the data there are only zeros, thus a caller must look at left().
 */
class BitReader {
public:
    /**
     * Read the bits of some bytes.
     * @param data  The bytes. They must exist longer than this object.
     */
    explicit BitReader(ByteView data)
        : data_(data), left_(static_cast<std::int64_t>(data.size()) * 8) {}

    /** Get the number of bits that are left. It is negative if the caller read too many bits. */
    std::int64_t left() const noexcept { return left_; }

    /**
     * Get the next bits, and do not use them.
     * @param count  The number of bits, from 1 to 32.
     */
    std::uint32_t peek(int count) noexcept {
        if (available_ < count) fill();
        return static_cast<std::uint32_t>(window_ >> (64 - count));
    }

    /**
     * Ignore bits.
     * @param count  The number of bits, from 0 to 32.
     */
    void skip(int count) noexcept {
        if (available_ < count) fill();
        window_ <<= count;
        available_ -= count;
        left_ -= count;
    }

    /**
     * Read bits.
     * @param count  The number of bits, from 0 to 32.
     */
    std::uint32_t take(int count) noexcept {
        if (count == 0) return 0;
        const std::uint32_t value = peek(count);
        skip(count);
        return value;
    }

    /**
     * Read bits with the same value, and the different bit after them.
     * @param bit  The value.
     * @return The number of bits with this value. At the end of the data, the
     *         result can be too small.
     */
    int run(bool bit) noexcept {
        int count = 0;
        while (left_ > 0) {
            const std::uint32_t bits = bit ? ~peek(32) : peek(32);
            const int equal = std::countl_zero(bits);
            count += equal;
            skip(equal);
            if (equal < 32) break;
        }
        skip(1);
        return count;
    }

    /** Ignore the other bits of the current byte, and get the bytes after it. */
    ByteView bytes() const noexcept {
        return left_ > 0 ? data_.last(static_cast<std::size_t>(left_ / 8)) : ByteView();
    }

private:
    /** Put the next bytes into the window. */
    void fill() noexcept {
        // Usually there are 32 bits at one time, which is faster.
        if (available_ <= 32 && data_.size() - next_ >= 4) {
            const std::uint8_t* const p = data_.data() + next_;
            const std::uint32_t value = std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 |
                                        std::uint32_t{p[2]} << 8 | p[3];
            window_ |= std::uint64_t{value} << (32 - available_);
            available_ += 32;
            next_ += 4;
            return;
        }
        while (available_ <= 56) {
            const std::uint64_t value = next_ < data_.size() ? data_[next_++] : 0;
            window_ |= value << (56 - available_);
            available_ += 8;
        }
    }

    ByteView data_;
    std::size_t next_ = 0;      ///< The first byte that is not in the window.
    std::uint64_t window_ = 0;  ///< The next bits, from the highest bit.
    int available_ = 0;         ///< The number of bits in the window.
    std::int64_t left_;
};

}  // namespace solidvnc::rdp
