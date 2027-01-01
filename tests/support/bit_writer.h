// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>


namespace solidvnc::test {

/** Writes bits. The highest bit of each byte is the first one. */
class BitWriter {
public:
    /**
     * Add bits.
     * @param value  The bits.
     * @param count  The number of bits, from 0 to 32.
     */
    BitWriter& put(std::uint32_t value, int count) {
        while (count-- > 0) {
            if (unused_ == 0) {
                data_.push_back(0);
                unused_ = 8;
            }
            --unused_;
            data_.back() = static_cast<std::uint8_t>(data_.back() | (value >> count & 1) << unused_);
        }
        return *this;
    }

    /**
     * Add bits with the same value.
     * @param bit    The value.
     * @param count  The number of bits.
     */
    BitWriter& repeat(bool bit, std::size_t count) {
        while (count-- > 0) put(bit, 1);
        return *this;
    }

    /** Get the number of bits in the last byte that have no value. */
    int unused() const noexcept { return unused_; }

    /** Get the bytes. */
    const std::vector<std::uint8_t>& data() const noexcept { return data_; }

private:
    std::vector<std::uint8_t> data_;
    int unused_ = 0;
};

}  // namespace solidvnc::test
