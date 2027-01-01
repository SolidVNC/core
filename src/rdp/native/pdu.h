// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The messages of RDP. Most of their numbers are little-endian.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/error.h"

namespace solidvnc::rdp {

/** The bytes of a message. */
using Bytes = std::vector<std::uint8_t>;
/** A view of bytes that a different object owns. */
using ByteView = std::span<const std::uint8_t>;

/** Reads the parts of one message. A message that is too short is an error. */
class PduReader {
public:
    /**
     * Read a message.
     * @param data  The message. It must exist longer than the reader.
     */
    explicit PduReader(ByteView data) : data_(data) {}

    /** Get the number of bytes that are left. */
    std::size_t left() const noexcept { return data_.size(); }

    /** Get the bytes that are left, and do not use them. */
    ByteView rest() const noexcept { return data_; }

    /**
     * Get bytes and go to the next ones.
     * @param count  The number of bytes.
     * @throws ProtocolError  The message is too short.
     */
    ByteView take(std::size_t count) {
        if (count > data_.size()) throw ProtocolError("A message of the RDP server is too short.");
        const ByteView part = data_.first(count);
        data_ = data_.subspan(count);
        return part;
    }

    /**
     * Get a part of the message as a message.
     * @param count  The number of bytes.
     */
    PduReader part(std::size_t count) { return PduReader(take(count)); }

    /**
     * Ignore bytes.
     * @param count  The number of bytes.
     */
    void skip(std::size_t count) { static_cast<void>(take(count)); }

    /** Read one byte. */
    std::uint8_t u8() { return take(1)[0]; }

    /** Read a little-endian 16-bit value. */
    std::uint16_t u16() {
        const ByteView p = take(2);
        return static_cast<std::uint16_t>(p[0] | p[1] << 8);
    }

    /** Read a little-endian 32-bit value. */
    std::uint32_t u32() {
        const std::uint32_t low = u16();
        return low | std::uint32_t{u16()} << 16;
    }

    /** Read a big-endian 16-bit value. The outer layers of RDP use them. */
    std::uint16_t big16() {
        const ByteView p = take(2);
        return static_cast<std::uint16_t>(p[0] << 8 | p[1]);
    }

private:
    ByteView data_;
};

/**
 * Makes one message. The number functions of the base class are big-endian,
 * thus use le16() and le32() for the values of RDP.
 */
class PduWriter : public ByteWriter {
public:
    /**
     * Add one byte.
     * @param value  The byte.
     */
    PduWriter& u8(std::uint8_t value) {
        ByteWriter::u8(value);
        return *this;
    }

    /**
     * Add a little-endian 16-bit value.
     * @param value  The value.
     */
    PduWriter& le16(std::uint32_t value) {
        u8(static_cast<std::uint8_t>(value)).u8(static_cast<std::uint8_t>(value >> 8));
        return *this;
    }

    /**
     * Add a little-endian 32-bit value.
     * @param value  The value.
     */
    PduWriter& le32(std::uint32_t value) { return le16(value).le16(value >> 16); }

    /**
     * Add zero bytes.
     * @param count  The number of bytes.
     */
    PduWriter& zeros(std::size_t count) {
        pad(count);
        return *this;
    }

    /**
     * Add bytes.
     * @param data  The bytes.
     */
    PduWriter& add(ByteView data) {
        bytes(data);
        return *this;
    }

    /**
     * Add bytes.
     * @param data  The bytes.
     */
    PduWriter& add(std::initializer_list<std::uint8_t> data) {
        return add(ByteView(data.begin(), data.size()));
    }

    /**
     * Add UTF-16 text in a field with a fixed size. The function removes the
     * characters that do not fit, and there is always a 0 at the end.
     * @param text   The text, as the result of toUtf16().
     * @param count  The size of the field in bytes.
     */
    PduWriter& field(ByteView text, std::size_t count) {
        const ByteView used = text.first(std::min(text.size(), count - 2));
        return add(used).zeros(count - used.size());
    }
};

/**
 * Change UTF-8 text to little-endian UTF-16 bytes, without a 0 at the end.
 * @param text  The UTF-8 text.
 */
Bytes toUtf16(std::string_view text);

/**
 * Divide "DOMAIN\user" in its two parts. The first part can be empty.
 * @param name  The text that the user typed.
 */
std::pair<std::string_view, std::string_view> splitUserName(std::string_view name);

}  // namespace solidvnc::rdp
