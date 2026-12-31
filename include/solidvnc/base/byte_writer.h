// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace solidvnc {

/**
 * Makes one message from big-endian values.
 * Each function returns the writer, so that you can join the calls.
 */
class ByteWriter {
public:
    /**
     * Add one byte.
     * @param value  The byte.
     */
    ByteWriter& u8(std::uint8_t value) {
        bytes_.push_back(value);
        return *this;
    }

    /**
     * Add a 16-bit value.
     * @param value  The value.
     */
    ByteWriter& u16(std::uint16_t value) {
        return u8(static_cast<std::uint8_t>(value >> 8)).u8(static_cast<std::uint8_t>(value));
    }

    /**
     * Add a 32-bit value.
     * @param value  The value.
     */
    ByteWriter& u32(std::uint32_t value) {
        return u16(static_cast<std::uint16_t>(value >> 16)).u16(static_cast<std::uint16_t>(value));
    }

    /**
     * Add a signed 32-bit value.
     * @param value  The value.
     */
    ByteWriter& s32(std::int32_t value) { return u32(static_cast<std::uint32_t>(value)); }

    /**
     * Add zero bytes.
     * @param count  The number of bytes.
     */
    ByteWriter& pad(std::size_t count) {
        bytes_.insert(bytes_.end(), count, std::uint8_t{0});
        return *this;
    }

    /**
     * Add bytes.
     * @param data  The bytes.
     */
    ByteWriter& bytes(std::span<const std::uint8_t> data) {
        bytes_.insert(bytes_.end(), data.begin(), data.end());
        return *this;
    }

    /**
     * Add the bytes of a text, without its length.
     * @param value  The text.
     */
    ByteWriter& text(std::string_view value) {
        bytes_.insert(bytes_.end(), value.begin(), value.end());
        return *this;
    }

    /** Get the message. */
    std::span<const std::uint8_t> data() const noexcept { return bytes_; }

    /** Write zeros on a message that has a secret. */
    void wipe() noexcept {
        for (volatile std::uint8_t& byte : bytes_) byte = 0;
    }

private:
    std::vector<std::uint8_t> bytes_;
};

}  // namespace solidvnc
