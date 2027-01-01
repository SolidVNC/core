// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "bulk.h"

#include <bit>
#include <cstring>

#include "bit_writer.h"

namespace solidvnc::test {

using namespace rdp;

namespace {

/** The codes for distances: the code, its length, and the number of bits after it. */
constexpr struct {
    std::uint16_t code;
    std::uint8_t length;
    std::uint8_t bits;
} kDistances[] = {
    {0b10001, 5, 5},    {0b10010, 5, 7},    {0b10011, 5, 9},     {0b10100, 5, 10},
    {0b10101, 5, 12},   {0b101100, 6, 14},  {0b101101, 6, 15},   {0b1011100, 7, 18},
    {0b1011101, 7, 20}, {0b10111100, 8, 20}, {0b10111101, 8, 21},
};

/** The bytes with a short code. The codes of each length have consecutive numbers. */
constexpr struct {
    std::uint16_t firstCode;
    std::uint8_t length;
    const char* bytes;
    std::size_t count;
} kBytes[] = {
    {0b11000, 5, "\x00\x01", 2},
    {0b110100, 6, "\x02\x03\xFF", 3},
    {0b1101110, 7, "\x04\x05\x06\x07\x08\x09\x0A\x0B\x3A\x3B\x3C\x3D\x3E\x3F\x40\x80", 16},
    {0b11111100, 8, "\x0C\x38\x39\x66", 4},
};

/**
 * Write a byte.
 * @param out   The destination.
 * @param byte  The byte.
 */
void putByte(BitWriter& out, std::uint8_t byte) {
    for (const auto& group : kBytes) {
        for (std::size_t i = 0; i < group.count; ++i) {
            if (static_cast<std::uint8_t>(group.bytes[i]) != byte) continue;
            out.put(static_cast<std::uint32_t>(group.firstCode + i), group.length);
            return;
        }
    }
    out.put(0, 1).put(byte, 8);
}

/**
 * Write a distance. A distance of 0 starts data without compression.
 * @param out       The destination.
 * @param distance  The distance.
 */
void putDistance(BitWriter& out, std::size_t distance) {
    std::size_t base = 0;
    for (const auto& code : kDistances) {
        if (distance < base + (std::size_t{1} << code.bits)) {
            out.put(code.code, code.length);
            out.put(static_cast<std::uint32_t>(distance - base), code.bits);
            return;
        }
        base += std::size_t{1} << code.bits;
    }
}

/**
 * Write the number of repeated bytes.
 * @param out    The destination.
 * @param count  The number, from 3.
 */
void putCount(BitWriter& out, std::size_t count) {
    if (count == 3) {
        out.put(0, 1);
        return;
    }
    const int bits = static_cast<int>(std::bit_width(count)) - 1;
    out.repeat(true, static_cast<std::size_t>(bits - 1)).put(0, 1);
    out.put(static_cast<std::uint32_t>(count) & ((1U << bits) - 1), bits);
}

}  // namespace

Bytes BulkEncoder::encode(ByteView message, std::size_t partSize) {
    PduWriter out;
    if (message.size() <= partSize) {
        out.u8(0xE0).add(encodePart(message));
    } else {
        out.u8(0xE1);
        out.le16(static_cast<std::uint32_t>((message.size() + partSize - 1) / partSize));
        out.le32(static_cast<std::uint32_t>(message.size()));
        while (!message.empty()) {
            const std::size_t size = std::min(message.size(), partSize);
            const Bytes part = encodePart(message.first(size));
            out.le32(static_cast<std::uint32_t>(part.size())).add(part);
            message = message.subspan(size);
        }
    }
    return {out.data().begin(), out.data().end()};
}

Bytes BulkEncoder::encodePart(ByteView part) {
    constexpr std::size_t kMaxDistance = 2'400'000;
    constexpr std::size_t kPlainSize = 40;
    const std::size_t start = history_.size();
    history_.insert(history_.end(), part.begin(), part.end());
    BitWriter bits;
    PduWriter out;
    out.u8(0x24);
    /** Write the bits before data without compression. */
    const auto flush = [&] {
        out.add(bits.data());
        bits = BitWriter();
    };
    for (std::size_t i = start; i < history_.size();) {
        std::size_t count = 0;
        std::size_t distance = 0;
        if (i + 4 <= history_.size()) {
            std::uint32_t key;
            std::memcpy(&key, history_.data() + i, sizeof key);
            const auto [place, isNew] = places_.try_emplace(key, i);
            if (!isNew) {
                distance = i - place->second;
                place->second = i;
                if (distance <= kMaxDistance) {
                    while (i + count < history_.size() &&
                           history_[i + count] == history_[i + count - distance]) {
                        ++count;
                    }
                }
            }
        }
        if (count >= 4) {
            putDistance(bits, distance);
            putCount(bits, count);
            i += count;
        } else if (i % 1000 == 0 && i + kPlainSize <= history_.size()) {
            // A real encoder uses this for random data. Here it is for the test.
            putDistance(bits, 0);
            bits.put(kPlainSize, 15);
            flush();
            out.add(ByteView(history_).subspan(i, kPlainSize));
            i += kPlainSize;
        } else {
            putByte(bits, history_[i++]);
        }
    }
    const int unused = bits.unused();
    flush();
    out.u8(static_cast<std::uint8_t>(unused));
    return {out.data().begin(), out.data().end()};
}

}  // namespace solidvnc::test
