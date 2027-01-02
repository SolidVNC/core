// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "bulk.h"

#include <array>

#include "bit_reader.h"

namespace solidvnc::rdp {
namespace {

/** The largest distance to data that a message repeats. */
constexpr std::size_t kHistorySize = 2'500'000;

/** The maximum size of the data in one part. */
constexpr std::size_t kMaxPart = 65535;

/** The maximum size of a message. A screen with 3840 x 2160 pixels needs 33 MB. */
constexpr std::size_t kMaxMessage = 64 * 1024 * 1024;

/** One code of the compressed data. */
struct Code {
    std::uint16_t bits;      ///< The code.
    std::uint8_t length;     ///< The number of bits in the code.
    std::uint8_t valueBits;  ///< The number of bits after the code.
    bool repeats;            ///< True for a distance, and false for a byte.
    std::uint32_t base;      ///< The value of the bits after the code starts here.
};

/** The codes of MS-RDPEGFX 3.1.9.1.2. */
constexpr Code kCodes[] = {
    {0b0, 1, 8, false, 0},
    {0b10001, 5, 5, true, 0},
    {0b10010, 5, 7, true, 32},
    {0b10011, 5, 9, true, 160},
    {0b10100, 5, 10, true, 672},
    {0b10101, 5, 12, true, 1696},
    {0b11000, 5, 0, false, 0x00},
    {0b11001, 5, 0, false, 0x01},
    {0b101100, 6, 14, true, 5792},
    {0b101101, 6, 15, true, 22176},
    {0b110100, 6, 0, false, 0x02},
    {0b110101, 6, 0, false, 0x03},
    {0b110110, 6, 0, false, 0xFF},
    {0b1011100, 7, 18, true, 54944},
    {0b1011101, 7, 20, true, 317088},
    {0b1101110, 7, 0, false, 0x04},
    {0b1101111, 7, 0, false, 0x05},
    {0b1110000, 7, 0, false, 0x06},
    {0b1110001, 7, 0, false, 0x07},
    {0b1110010, 7, 0, false, 0x08},
    {0b1110011, 7, 0, false, 0x09},
    {0b1110100, 7, 0, false, 0x0A},
    {0b1110101, 7, 0, false, 0x0B},
    {0b1110110, 7, 0, false, 0x3A},
    {0b1110111, 7, 0, false, 0x3B},
    {0b1111000, 7, 0, false, 0x3C},
    {0b1111001, 7, 0, false, 0x3D},
    {0b1111010, 7, 0, false, 0x3E},
    {0b1111011, 7, 0, false, 0x3F},
    {0b1111100, 7, 0, false, 0x40},
    {0b1111101, 7, 0, false, 0x80},
    {0b10111100, 8, 20, true, 1365664},
    {0b10111101, 8, 21, true, 2414240},
    {0b11111100, 8, 0, false, 0x0C},
    {0b11111101, 8, 0, false, 0x38},
    {0b11111110, 8, 0, false, 0x39},
    {0b11111111, 8, 0, false, 0x66},
    {0b101111100, 9, 22, true, 4511392},
    {0b101111101, 9, 23, true, 8705696},
    {0b101111110, 9, 24, true, 17094304},
};

constexpr int kLongestCode = 9;

/** Make a table that gives the code for each value of the next 9 bits. */
constexpr auto makeTable() {
    std::array<Code, 1 << kLongestCode> table{};
    for (const Code& code : kCodes) {
        const int free = kLongestCode - code.length;
        for (int i = 0; i < 1 << free; ++i) {
            table[static_cast<std::size_t>(code.bits << free | i)] = code;
        }
    }
    return table;
}

constexpr auto kTable = makeTable();

/** Stop because the data is not correct. */
[[noreturn]] void fail() { throw ProtocolError("The compressed data of the RDP server is not correct."); }

/**
 * Read the number of bytes that a command repeats. A larger number has a longer code.
 * @param in  The bits.
 */
std::size_t readCount(BitReader& in) {
    const int ones = in.run(true);
    if (ones == 0) return 3;
    if (ones > 15) fail();  // The number is larger than a part.
    return (std::size_t{2} << ones) + in.take(ones + 1);
}

}  // namespace

ByteView BulkDecoder::decode(ByteView message) {
    constexpr std::uint8_t kOnePart = 0xE0;
    constexpr std::uint8_t kManyParts = 0xE1;
    PduReader in(message);
    output_.clear();
    const std::uint8_t type = in.u8();
    if (type == kOnePart) {
        decodePart(in);
        return output_;
    }
    if (type != kManyParts) fail();
    const int count = in.u16();
    const std::size_t size = in.u32();
    if (size > kMaxMessage) throw LimitError("A picture message of the RDP server is too large.");
    for (int i = 0; i < count; ++i) decodePart(in.part(in.u32()));
    if (output_.size() != size) fail();
    return output_;
}

void BulkDecoder::decodePart(PduReader in) {
    constexpr int kTypeMask = 0x0F;
    constexpr int kRdp8 = 4;
    constexpr int kCompressed = 0x20;
    /** A large window needs fewer moves of the old data. */
    constexpr std::size_t kWindowSize = 2 * kHistorySize + kMaxPart;
    if (window_.empty()) {
        window_.resize(kWindowSize);
        position_ = kHistorySize;  // Before the first data there are only zeros.
    } else if (window_.size() - position_ < kMaxPart) {
        std::copy_n(window_.data() + position_ - kHistorySize, kHistorySize, window_.data());
        position_ = kHistorySize;
    }
    start_ = position_;
    const std::uint8_t header = in.u8();
    if ((header & kTypeMask) != kRdp8) fail();
    if (header & kCompressed) {
        expand(in.rest());
    } else {
        add(in.rest());
    }
    if (output_.size() + (position_ - start_) > kMaxMessage) {
        throw LimitError("A picture message of the RDP server is too large.");
    }
    output_.insert(output_.end(), window_.data() + start_, window_.data() + position_);
}

void BulkDecoder::expand(ByteView data) {
    if (data.empty()) fail();
    const std::int64_t unused = data.back();
    data = data.first(data.size() - 1);
    if (unused > 7 || (data.empty() && unused > 0)) fail();
    BitReader in(data);
    while (in.left() > unused) {
        const Code& code = kTable[in.peek(kLongestCode)];
        if (code.length == 0) fail();
        in.skip(code.length);
        const std::uint32_t value = code.base + in.take(code.valueBits);
        if (!code.repeats) {
            if (position_ - start_ == kMaxPart) fail();
            window_[position_++] = static_cast<std::uint8_t>(value);
        } else if (value != 0) {
            repeat(value, readCount(in));
        } else {
            // Data without compression, from the start of the next byte.
            const std::size_t count = in.take(15);
            const ByteView bytes = in.bytes();
            if (count > bytes.size()) fail();
            add(bytes.first(count));
            in = BitReader(bytes.subspan(count));
        }
    }
    if (in.left() < unused) fail();
}

void BulkDecoder::add(ByteView data) {
    if (data.size() > kMaxPart - (position_ - start_)) fail();
    std::copy(data.begin(), data.end(), window_.data() + position_);
    position_ += data.size();
}

void BulkDecoder::repeat(std::size_t distance, std::size_t count) {
    if (distance > kHistorySize || count > kMaxPart - (position_ - start_)) fail();
    std::uint8_t* const to = window_.data() + position_;
    const std::uint8_t* const from = to - distance;
    if (distance >= count) {
        std::copy_n(from, count, to);
    } else {
        // The new data is a part of the source, thus copy one byte after the other.
        for (std::size_t i = 0; i < count; ++i) to[i] = from[i];
    }
    position_ += count;
}

}  // namespace solidvnc::rdp
