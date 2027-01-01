// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "expander.h"

#include "solidvnc/base/error.h"

namespace solidvnc::ica {
namespace {

/** Reads the codes. The first bit is the highest bit of a byte. */
class CodeReader {
public:
    /**
     * Make a reader.
     * @param data  The compressed data.
     */
    explicit CodeReader(std::span<const std::uint8_t> data) : data_(data) {}

    /**
     * Read a code.
     * @param bits  The number of bits in a code for a string.
     * @return The code, or -1 at the end of the data.
     */
    int read(int bits) {
        constexpr int kByteBits = 9;
        // The first bit tells if the code is a byte or a string.
        const int length = peek(1) == 0 ? kByteBits : bits;
        if (position_ + static_cast<std::size_t>(length) > data_.size() * 8) return -1;
        const int mask = (1 << (length - 1)) - 1;
        const int value = peek(length) & mask;
        const bool single = peek(1) == 0;
        position_ += static_cast<std::size_t>(length);
        return single ? value : 0x100 + (~value & mask);
    }

private:
    /**
     * Get the next bits. The bits after the end are 0.
     * @param count  The number of bits, from 1 to 16.
     */
    int peek(int count) const {
        const std::size_t index = position_ / 8;
        unsigned value = 0;
        for (std::size_t i = index; i < index + 3; ++i) {
            value = value << 8 | (i < data_.size() ? data_[i] : 0U);
        }
        const int shift = 24 - static_cast<int>(position_ % 8) - count;
        return static_cast<int>(value >> shift & ((1U << count) - 1));
    }

    std::span<const std::uint8_t> data_;
    std::size_t position_ = 0;
};

}  // namespace

void Expander::reset() {
    for (int i = 0; i < kSingles; ++i) {
        const auto byte = static_cast<std::uint8_t>(i);
        entries_[static_cast<std::size_t>(i)] = {0, 1, byte, byte};
    }
    next_ = kSingles;
    limit_ = 2;
    bits_ = 2;
}

void Expander::append(int code, Bytes& out) const {
    const Entry* entry = &entries_[static_cast<std::size_t>(code)];
    out.resize(out.size() + entry->length);
    // The dictionary gives the bytes from the last one to the first one.
    std::uint8_t* position = out.data() + out.size();
    for (int left = entry->length; left > 0; --left) {
        *--position = entry->last;
        entry = &entries_[entry->prefix];
    }
}

void Expander::expand(std::span<const std::uint8_t> data, Bytes& out) {
    constexpr int kFull = kCodes - 1;
    CodeReader reader(data);
    int last = -1;  // The code before this one. A packet and a reset start without it.
    while (true) {
        if (last >= 0 && next_ >= kFull) {
            reset();
            last = -1;
        }
        // The compressor makes the codes longer after it adds a string, and
        // the first code of a packet adds none.
        const bool oneShorter = last < 0 && limit_ > 2 && next_ - limit_ / 2 == kSingles - 1;
        const int code = reader.read(oneShorter ? bits_ - 1 : bits_);
        if (code < 0) return;
        const bool isNew = last >= 0 && code == next_;
        if (code >= next_ && !isNew) {
            throw ProtocolError("The compressed data of the server is not correct.");
        }
        if (last >= 0) {
            const Entry& prefix = entries_[static_cast<std::size_t>(last)];
            const std::uint8_t byte =
                isNew ? prefix.first : entries_[static_cast<std::size_t>(code)].first;
            entries_[static_cast<std::size_t>(next_)] = {
                static_cast<std::uint16_t>(last), static_cast<std::uint16_t>(prefix.length + 1),
                prefix.first, byte};
            ++next_;
            if (next_ - (kSingles - 1) >= limit_) {
                limit_ *= 2;
                ++bits_;
            }
        }
        append(code, out);
        last = code;
    }
}

}  // namespace solidvnc::ica
