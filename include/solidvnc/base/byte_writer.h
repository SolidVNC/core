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
     * Add a 64-bit value.
     * @param value  The value.
     */
    ByteWriter& u64(std::uint64_t value) {
        return u32(static_cast<std::uint32_t>(value >> 32)).u32(static_cast<std::uint32_t>(value));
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

    /**
     * Add bytes that the caller writes.
     * @param count  The number of bytes.
     * @return The first new byte. The pointer is correct until the next call on this writer.
     */
    std::uint8_t* extend(std::size_t count) {
        bytes_.resize(bytes_.size() + count);
        return bytes_.data() + bytes_.size() - count;
    }

    /** Get the number of bytes. */
    std::size_t size() const noexcept { return bytes_.size(); }

    /**
     * Change one byte of the message.
     * @param position  The position. It must be less than size().
     * @param value     The new value.
     */
    void setU8(std::size_t position, std::uint8_t value) { bytes_[position] = value; }

    /**
     * Remove the bytes after a position, for example the end of extend().
     * @param count  The number of bytes that stay. It must not be more than size().
     */
    void truncate(std::size_t count) { bytes_.resize(count); }

    /** Remove the message, but keep the memory for the next one. */
    void clear() noexcept { bytes_.clear(); }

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
