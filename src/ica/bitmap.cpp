// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/thinwire.md describes the formats.
#include "bitmap.h"

#include <algorithm>
#include <numeric>

#include "solidvnc/base/error.h"

namespace solidvnc::ica {
namespace {

constexpr std::uint8_t kEscape = 0x82;  ///< The byte that starts a run.

/** Reads a number of bits at a time. The first bit is the highest bit of a byte. */
class BitReader {
public:
    /**
     * Make a reader.
     * @param data  The bytes.
     */
    explicit BitReader(std::span<const std::uint8_t> data) : data_(data) {}

    /**
     * Read a number.
     * @param bits  The number of bits, from 1 to 8.
     */
    std::uint8_t read(int bits) {
        if (position_ + static_cast<std::size_t>(bits) > data_.size() * 8) {
            throw ProtocolError("A picture of the server is not complete.");
        }
        const std::size_t index = position_ / 8;
        const unsigned low = index + 1 < data_.size() ? data_[index + 1] : 0;
        const unsigned two = static_cast<unsigned>(data_[index]) << 8 | low;
        const int shift = 16 - static_cast<int>(position_ % 8) - bits;
        position_ += static_cast<std::size_t>(bits);
        return static_cast<std::uint8_t>(two >> shift & ((1U << bits) - 1));
    }

private:
    std::span<const std::uint8_t> data_;
    std::size_t position_ = 0;  ///< The number of bits that read() gave.
};

}  // namespace

std::vector<std::uint8_t> expandRuns(std::span<const std::uint8_t> data, std::size_t limit) {
    std::vector<std::uint8_t> out;
    std::size_t position = 0;
    const auto next = [&] {
        if (position == data.size()) throw ProtocolError("A picture of the server is not complete.");
        return data[position++];
    };
    while (position < data.size()) {
        std::uint8_t value = next();
        std::size_t count = 1;
        // An escape byte at the end is a normal byte.
        if (value == kEscape && position < data.size()) {
            const std::uint8_t code = next();
            if (code != 0xFF) {
                count = code & 0x1F;
                count = code & 0x20 ? count << 8 | next() : count + 2;
                const int fill = code >> 6;
                value = fill == 0 ? next() : fill == 1 ? 0x00 : 0xFF;
            }
        }
        if (count > limit - out.size()) throw ProtocolError("A picture of the server is too long.");
        out.insert(out.end(), count, value);
    }
    return out;
}

std::vector<std::uint8_t> unpackPixels(std::span<const std::uint8_t> data, int format, int depth,
                                       std::size_t count) {
    if (format < 1 || format > 4) throw ProtocolError("The server used an unknown pixel format.");
    BitReader reader(data);
    const int tableSizes[] = {2, 4, 16, 14};
    std::array<std::uint8_t, 16> table{};
    for (int i = 0; i < tableSizes[format - 1]; ++i) {
        table[static_cast<std::size_t>(i)] = reader.read(depth);
    }
    std::vector<std::uint8_t> out;
    out.reserve(count);
    if (format < 4) {
        const int bits = 1 << (format - 1);
        while (out.size() < count) {
            std::uint8_t value = table[reader.read(bits)];
            if (depth == 4) {
                value = static_cast<std::uint8_t>(value << 4 | table[reader.read(bits)]);
            }
            out.push_back(value);
        }
        return out;
    }
    while (out.size() < count) {
        constexpr int kOneByte = 14;  // All of the lower numbers are in the color table.
        const int code = reader.read(4);
        if (code < kOneByte) {
            out.push_back(table[static_cast<std::size_t>(code)]);
            continue;
        }
        int length = 1;
        if (code > kOneByte) {
            const int number = reader.read(1);
            length = number == 0 ? reader.read(3) + 1 : 0;
            if (number != 0) {
                reader.read(3);
                length = reader.read(8) + 9;
            }
        }
        for (int i = 0; i < length && out.size() < count; ++i) out.push_back(reader.read(8));
    }
    return out;
}

ColorMap sameColors() {
    ColorMap map;
    std::iota(map.begin(), map.end(), std::uint8_t{0});
    return map;
}

ColorMap standardColors() {
    constexpr std::array<std::uint8_t, 16> kPositions{0x00, 0x01, 0x02, 0x03, 0x04, 0x05,
                                                      0x06, 0xF8, 0x07, 0xF9, 0xFA, 0xFB,
                                                      0xFC, 0xFD, 0xFE, 0xFF};
    ColorMap map{};
    std::copy(kPositions.begin(), kPositions.end(), map.begin());
    return map;
}

std::uint64_t Bitmap::tag() const {
    return static_cast<std::uint64_t>(size.width) | static_cast<std::uint64_t>(size.height) << 16 |
           static_cast<std::uint64_t>(depth) << 32 | static_cast<std::uint64_t>(skip) << 40;
}

Bitmap Bitmap::fromTag(std::uint64_t tag, std::vector<std::uint8_t> data) {
    Bitmap bitmap;
    bitmap.size = {static_cast<int>(tag & 0xFFFF), static_cast<int>(tag >> 16 & 0xFFFF)};
    bitmap.depth = static_cast<int>(tag >> 32 & 0xFF);
    bitmap.skip = static_cast<int>(tag >> 40 & 0xFF);
    bitmap.data = std::move(data);
    // The server can use the handle of a different object, for example of a letter.
    const bool known = bitmap.depth == 1 || bitmap.depth == 4 || bitmap.depth == 8;
    if (!known || bitmap.data.size() != static_cast<std::size_t>(bitmap.rowBytes()) *
                                            static_cast<std::size_t>(bitmap.size.height)) {
        throw ProtocolError("The server used an object of the cache as a picture.");
    }
    return bitmap;
}

Raster Bitmap::raster(const ColorMap& colors) const {
    Raster result(size);
    const int stride = rowBytes();
    const int mask = (1 << depth) - 1;
    for (int y = 0; y < size.height; ++y) {
        const std::uint8_t* in = data.data() + static_cast<std::ptrdiff_t>(y) * stride;
        std::uint8_t* out = result.row(y);
        for (int x = 0; x < size.width; ++x) {
            const int bit = (x + skip) * depth;
            const int value = in[bit / 8] >> (8 - depth - bit % 8) & mask;
            out[x] = colors[static_cast<std::size_t>(value)];
        }
    }
    return result;
}

Bitmap packRaster(const Raster& raster, int depth) {
    Bitmap bitmap{raster.size(), depth, 0, {}};
    const int stride = bitmap.rowBytes();
    bitmap.data.resize(static_cast<std::size_t>(stride) *
                       static_cast<std::size_t>(bitmap.size.height));
    for (int y = 0; y < bitmap.size.height; ++y) {
        std::uint8_t* out = bitmap.data.data() + static_cast<std::ptrdiff_t>(y) * stride;
        for (int x = 0; x < bitmap.size.width; ++x) {
            const int bit = x * depth;
            out[bit / 8] |= static_cast<std::uint8_t>(raster.row(y)[x] << (8 - depth - bit % 8));
        }
    }
    return bitmap;
}

}  // namespace solidvnc::ica
