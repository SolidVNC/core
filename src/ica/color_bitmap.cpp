// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/thinwire.md describes the compression.
#include "color_bitmap.h"

#include <algorithm>
#include <array>
#include <utility>

namespace solidvnc::ica {
namespace {

/** The colors that a new color table has, for pictures with 15 bits for each pixel. */
constexpr std::array<std::uint16_t, 128> kFrequentColors15{
    0x0000, 0x6110, 0x2000, 0x7E1F, 0x4000, 0x2110, 0x6000, 0x0110, 0x63FF, 0x0000, 0x43FF, 0x7F08,
    0x23FF, 0x7E18, 0x03FF, 0x6739, 0x03F0, 0x6118, 0x23F0, 0x4118, 0x43F0, 0x2118, 0x63F0, 0x0118,
    0x011F, 0x5AD6, 0x7F00, 0x211F, 0x411F, 0x7E10, 0x611F, 0x0000, 0x4100, 0x2010, 0x6100, 0x0010,
    0x0100, 0x6010, 0x2100, 0x7F1F, 0x7F18, 0x0000, 0x0000, 0x0000, 0x0842, 0x0000, 0x7E08, 0x7BDE,
    0x23E0, 0x2018, 0x03E0, 0x0018, 0x63E0, 0x6018, 0x43E0, 0x4018, 0x401F, 0x7F10, 0x601F, 0x35AD,
    0x001F, 0x0000, 0x7E00, 0x201F, 0x39CE, 0x0000, 0x7D08, 0x4A52, 0x7FE0, 0x7C18, 0x0000, 0x0000,
    0x0200, 0x6310, 0x2200, 0x7C1F, 0x4200, 0x2310, 0x6200, 0x0310, 0x031F, 0x0000, 0x7D00, 0x231F,
    0x431F, 0x7C10, 0x631F, 0x0421, 0x6318, 0x0208, 0x4318, 0x2208, 0x2318, 0x4208, 0x0318, 0x6208,
    0x7D18, 0x2529, 0x56B5, 0x0000, 0x0000, 0x0000, 0x7FF0, 0x7C08, 0x4300, 0x2210, 0x6300, 0x0210,
    0x0300, 0x6210, 0x2300, 0x7D1F, 0x421F, 0x7D10, 0x621F, 0x0000, 0x021F, 0x6B5A, 0x7C00, 0x221F,
    0x7FFF, 0x2218, 0x0218, 0x6308, 0x6218, 0x0308, 0x4218, 0x2308};

/** The colors that a new color table has, for pictures with 24 bits for each pixel. */
constexpr std::array<std::uint32_t, 128> kFrequentColors24{
    0x000000, 0xFF8000, 0xECECEC, 0xBFBFBF, 0xC7C7C7, 0x949494, 0xDEDEDE, 0x8D8D8D, 0x000080,
    0xFF8080, 0xC2C2C2, 0x919191, 0x0000C0, 0xFF80C0, 0xF0F0F0, 0xA3A3A3, 0x800000, 0xFFC000,
    0xE3E3E3, 0xB0B0B0, 0xC000C0, 0xC8C8C8, 0xD1D1D1, 0x828282, 0xC00000, 0x800080, 0xCDCDCD,
    0x9E9E9E, 0x8000C0, 0xFFC0C0, 0xFFFFFF, 0xACACAC, 0xEBEBEB, 0xB8B8B8, 0xFF0000, 0x008000,
    0xC0FFFF, 0xD9D9D9, 0xC0C0C0, 0x939393, 0xC5C5C5, 0x969696, 0x008080, 0xC0C000, 0x80FFFF,
    0xF7F7F7, 0xFF00C0, 0x0080C0, 0xE4E4E4, 0xB7B7B7, 0x808000, 0x00C000, 0xD6D6D6, 0x858585,
    0xC080C0, 0xCFCFCF, 0xCACACA, 0x999999, 0x808080, 0xC08000, 0x00FFFF, 0xF8F8F8, 0x8080C0,
    0x00C0C0, 0x00FFC0, 0xD0D0D0, 0x8080FF, 0x00C0FF, 0x00FF80, 0xE2E2E2, 0xFBFBFB, 0xA8A8A8,
    0xFEFEFE, 0xADADAD, 0xC080FF, 0xE7E7E7, 0x00FF00, 0xCCCCCC, 0xD5D5D5, 0x868686, 0x80FFC0,
    0xDFDFDF, 0xFF00FF, 0x0080FF, 0xC0FF00, 0x80FF80, 0xF4F4F4, 0xA7A7A7, 0xC0FFC0, 0xF1F1F1,
    0xC0C0FF, 0xE8E8E8, 0x80FF00, 0xC0FF80, 0xDADADA, 0x898989, 0x8000FF, 0xFFC0FF, 0xFFFFC0,
    0xD7D7D7, 0xFCFCFC, 0xAFAFAF, 0xFFFF80, 0xE5E5E5, 0xC000FF, 0xE0E0E0, 0xF9F9F9, 0xAAAAAA,
    0xD2D2D2, 0x818181, 0xFFFF00, 0xCBCBCB, 0x0000FF, 0xFF80FF, 0xD8D8D8, 0x8B8B8B, 0xF3F3F3,
    0xA0A0A0, 0xEAEAEA, 0xB9B9B9, 0xEFEFEF, 0xBCBCBC, 0xF6F6F6, 0xA5A5A5, 0xDDDDDD, 0x8E8E8E,
    0xC4C4C4, 0x979797};

/** If a picture is smaller, the server does not compress it. */
constexpr std::size_t kSmallPicture = 32;

/** The types of compression. */
enum class Codec : int {
    Runs = 1,
    Changes = 2,  ///< Runs, and each new color is the difference from the last one.
};

/** The properties of a pixel with 8 bits. */
struct Format8 {
    using Value = std::uint8_t;
    static constexpr Value kWhite = 0xFF;
};

/** The properties of a pixel with 15 bits. */
struct Format15 {
    using Value = std::uint16_t;
    static constexpr Value kWhite = 0x7FFF;
    static constexpr int kChannel = 5;
    static constexpr const auto& kFrequentColors = kFrequentColors15;

    /**
     * Get the position of a color in the color table.
     * @param color  The color.
     */
    static constexpr std::uint32_t hash(std::uint32_t color) {
        return color ^ color >> 4 ^ color >> 7 ^ color >> 13;
    }

    /**
     * Read a color that is not in the color table.
     * @param reader  The source.
     * @param first   The first byte, which has the value 0x80 or more.
     */
    static Value readNew(ObjectReader& reader, std::uint32_t first) {
        return static_cast<Value>((first & 0x7F) << 8 | reader.u8());
    }
};

/** The properties of a pixel with 24 bits. */
struct Format24 {
    using Value = std::uint32_t;
    static constexpr Value kWhite = 0xFFFFFF;
    static constexpr int kChannel = 8;
    static constexpr const auto& kFrequentColors = kFrequentColors24;

    /**
     * Get the position of a color in the color table.
     * @param color  The color.
     */
    static constexpr std::uint32_t hash(std::uint32_t color) {
        return color ^ color >> 5 ^ color >> 11 ^ color >> 15 ^ color >> 20;
    }

    /**
     * Read a color that is not in the color table.
     * @param reader  The source. The first byte does not have a part of the color.
     */
    static Value readNew(ObjectReader& reader, std::uint32_t) { return reader.u24(); }
};

/**
 * Read a length that does not fit in the first byte of a command.
 * @param reader  The source.
 */
std::size_t readLongLength(ObjectReader& reader) {
    std::uint32_t length = reader.u8();
    if (length == 0xFF) length = reader.u16();
    if (length == 0xFFFF) length = reader.u32();
    return length;
}

/** The lengths in a compression command. */
struct RunLengths {
    std::size_t pixels = 0;  ///< The number of pixels before the run.
    std::size_t run = 0;     ///< The length of the run.
};

/**
 * Read the lengths of a command. A frequent pair of lengths is one code.
 * @param reader  The source.
 * @param code    The code, from 0 to 63.
 */
RunLengths readLengths(ObjectReader& reader, std::uint32_t code) {
    /** A group of codes. The last code of a group tells that one length follows. */
    struct Group {
        std::uint32_t last;    ///< The last code.
        std::uint32_t first;   ///< The value of the first code for the length that changes.
        std::uint32_t fixed;   ///< The other length.
        bool changesRun;       ///< True if the length of the run changes.
    };
    constexpr Group kGroups[] = {
        {23, 0, 0, true}, {35, 0, 1, true},  {41, 0, 2, true},
        {53, 3, 0, false}, {59, 3, 1, false}, {62, 3, 2, false},
    };
    constexpr std::uint32_t kTwoLong = 63;
    RunLengths lengths;
    if (code == kTwoLong) {
        lengths.pixels = readLongLength(reader);
        lengths.run = readLongLength(reader);
    } else {
        std::uint32_t start = 0;
        const Group* group = kGroups;
        for (; code > group->last; ++group) start = group->last + 1;
        const std::size_t length =
            code == group->last ? readLongLength(reader) : code - start + group->first;
        lengths = group->changesRun ? RunLengths{group->fixed, length}
                                    : RunLengths{length, group->fixed};
    }
    ++lengths.run;
    return lengths;
}

/** Reads pixels that are not compressed. */
template <class Format>
class PlainPixels {
public:
    /**
     * Read pixels.
     * @param reader  The source.
     * @param out     Receives the pixels.
     */
    void read(ObjectReader& reader, std::span<typename Format::Value> out, std::uint32_t) {
        if constexpr (sizeof(out[0]) == 1) {
            const auto data = reader.take(out.size());
            std::copy(data.begin(), data.end(), out.begin());
        } else {
            constexpr int kBytes = (3 * Format::kChannel + 7) / 8;
            for (auto& pixel : out) {
                pixel = static_cast<typename Format::Value>(reader.number(kBytes)) & Format::kWhite;
            }
        }
    }
};

/**
 * Reads pixels that are changes of the last pixel, or positions in a table
 * of colors. A balance tells which method gives shorter data.
 */
template <class Format>
class ChangedPixels {
public:
    using Value = typename Format::Value;

    /**
     * Read pixels.
     * @param reader  The source.
     * @param out     Receives the pixels.
     * @param last    The pixel before the first one.
     */
    void read(ObjectReader& reader, std::span<Value> out, std::uint32_t last) {
        if (balance_ > 0) {
            for (Value& pixel : out) pixel = static_cast<Value>(last = readChange(reader, last));
        } else {
            for (Value& pixel : out) pixel = readColor(reader);
        }
    }

private:
    /**
     * Read a color with the color table.
     * @param reader  The source.
     */
    Value readColor(ObjectReader& reader) {
        const std::uint32_t code = reader.u8();
        if (code >= table_.size()) {
            ++balance_;
            const Value color = Format::readNew(reader, code);
            const std::size_t pair = (Format::hash(color) & 0x3F) * 2;
            table_[pair + 1] = std::exchange(table_[pair], color);
            return color;
        }
        --balance_;
        const Value color = table_[code];
        // The last color of a pair is always the first one.
        if (code & 1) std::swap(table_[code], table_[code - 1]);
        return color;
    }

    /**
     * Read a difference.
     * @param reader  The source.
     * @param last    The last color.
     * @return The new color.
     */
    std::uint32_t readChange(ObjectReader& reader, std::uint32_t last) {
        const std::uint32_t first = reader.u8();
        if constexpr (Format::kChannel == 5) {
            if (first < 0x80) {
                ++balance_;
                return change(last, first >> 2 & 3, first >> 4, first & 3);
            }
            --balance_;
            const std::uint32_t second = reader.u8();
            return change(last, second >> 3, (first << 3 & 0x18) | (second & 7),
                          first >> 2 & 0x1F);
        } else {
            if (first < 0x80) {
                ++balance_;
                const std::uint32_t second = reader.u8();
                return change(last, second >> 3, (first >> 2 & 0x18) | (second & 7), first & 0x1F);
            }
            if (first < 0xC0) {
                balance_ += 2;
                return change(last, first >> 4 & 3, first >> 2 & 3, first & 3);
            }
            if (first < 0xE0) {
                --balance_;
                const std::uint32_t rest = reader.u16();
                return change(last, rest >> 9, rest >> 1 & 0x7F,
                              (first << 2 & 0x7C) | (rest >> 7 & 2) | (rest & 1));
            }
            balance_ -= 2;
            const std::uint32_t rest = reader.u24();
            return change(last, rest >> 16, rest >> 8 & 0xFF, rest & 0xFF);
        }
    }

    /**
     * Add a difference to a color. The low bit of each value is the sign.
     * @param color  The color.
     * @param red    The difference of the red part.
     * @param green  The difference of the green part.
     * @param blue   The difference of the blue part.
     */
    static std::uint32_t change(std::uint32_t color, std::uint32_t red, std::uint32_t green,
                                std::uint32_t blue) {
        const auto value = [](std::uint32_t code) {
            constexpr std::uint32_t kMaximum = (1U << Format::kChannel) - 1;
            return code & 1 ? kMaximum - (code >> 1) : code >> 1;
        };
        // The server adds the full color as one number, thus the parts can change each other.
        return (color + (value(red) << 2 * Format::kChannel) + (value(green) << Format::kChannel) +
                value(blue)) &
               Format::kWhite;
    }

    int balance_ = -10;
    std::array<Value, 128> table_ = Format::kFrequentColors;
};

/**
 * Expand a picture with 8 or more bits for each pixel. Each command gives
 * some pixels, then a run. The run has one color, or is a copy of the row
 * above it. Two colors can also alternate, which is good for text.
 * @param reader  The source.
 * @param width   The number of pixels in each row.
 * @param out     Receives the pixels.
 * @param pixels  Reads the pixels that are not in a run.
 */
template <class Format, class Pixels>
void expandPixels(ObjectReader& reader, std::size_t width, std::span<typename Format::Value> out,
                  Pixels pixels) {
    using Value = typename Format::Value;
    constexpr std::uint32_t kCopy = 0x80;
    constexpr std::uint32_t kNewColors = 0x40;
    Value last = 0;  // The pixel before the position.
    Value other = Format::kWhite;
    std::size_t at = 0;
    const auto above = [&](std::size_t index) { return index < width ? Value{0} : out[index - width]; };
    while (at < out.size()) {
        const std::uint32_t command = reader.u8();
        const RunLengths lengths = readLengths(reader, command & 0x3F);
        const std::size_t count = std::min(lengths.pixels, out.size() - at);
        if (command & kNewColors) {
            pixels.read(reader, out.subspan(at, count), last);
            if (count > 0) {
                other = count > 1 ? out[at + count - 2] : last;
                last = out[at + count - 1];
            }
            at += count;
        } else {
            for (std::size_t i = 0; i < count; ++i) {
                std::swap(last, other);
                out[at++] = last;
            }
        }
        const std::size_t run = std::min(lengths.run, out.size() - at);
        if (run == 0) break;
        if (!(command & kCopy)) {
            std::fill_n(out.begin() + static_cast<std::ptrdiff_t>(at), run, last);
            at += run;
            if (!(command & kNewColors) && at < out.size()) {
                std::swap(last, other);
                out[at++] = last;
            }
            continue;
        }
        for (const std::size_t end = at + run; at < end; ++at) out[at] = above(at);
        if (command & kNewColors) {
            if (out[at - 1] != last) other = std::exchange(last, out[at - 1]);
        } else if (at < out.size()) {
            // The run stopped, thus the next pixel is not the same as the one above it.
            if (above(at) != other) std::swap(last, other);
            out[at++] = last;
        }
    }
}

/**
 * Expand a picture with less than 8 bits for each pixel. The commands work
 * with full bytes.
 * @param reader  The source.
 * @param width   The number of bytes in each row.
 * @param out     Receives the bytes.
 */
void expandBytes(ObjectReader& reader, std::size_t width, std::span<std::uint8_t> out) {
    constexpr std::uint32_t kCopy = 0x80;
    std::size_t at = 0;
    while (at < out.size()) {
        const std::uint32_t command = reader.u8();
        std::size_t count = command >> 4 & 7;
        std::size_t run = command & 0xF;
        if (count == 7) count = readLongLength(reader);
        if (run == 15) run = readLongLength(reader);
        count = std::min(count, out.size() - at);
        PlainPixels<Format8>().read(reader, out.subspan(at, count), 0);
        at += count;
        const std::size_t end = at + std::min(run + 1, out.size() - at);
        const std::size_t distance = command & kCopy ? width : 1;
        for (; at < end; ++at) out[at] = at < distance ? std::uint8_t{0} : out[at - distance];
    }
}

/**
 * Read a picture with colors.
 * @param reader  The source.
 * @param size    The size.
 * @param codec   The type of compression.
 * @return The pixels in the format of the server.
 */
template <class Format>
BasicRaster<typename Format::Value> readPixels(ObjectReader& reader, Size size, Codec codec) {
    BasicRaster<typename Format::Value> raster(size);
    const auto width = static_cast<std::size_t>(size.width);
    const auto out = raster.pixels();
    if constexpr (Format::kWhite > 0xFF) {
        constexpr std::size_t kBytes = (3 * Format::kChannel + 7) / 8;
        if (out.size() * kBytes >= kSmallPicture && codec == Codec::Changes) {
            expandPixels<Format>(reader, width, out, ChangedPixels<Format>());
            return raster;
        }
        if (out.size() * kBytes >= kSmallPicture) {
            expandPixels<Format>(reader, width, out, PlainPixels<Format>());
            return raster;
        }
    } else if (out.size() >= kSmallPicture) {
        expandPixels<Format>(reader, width, out, PlainPixels<Format>());
        return raster;
    }
    PlainPixels<Format>().read(reader, out, 0);
    return raster;
}

/**
 * Read a picture with 1 or 4 bits for each pixel.
 * @param reader  The source.
 * @param size    The size.
 * @param depth   The bits for each pixel.
 */
Raster readPacked(ObjectReader& reader, Size size, int depth) {
    const auto width = static_cast<std::size_t>((size.width * depth + 7) / 8);
    std::vector<std::uint8_t> packed(width * static_cast<std::size_t>(size.height));
    if (packed.size() < kSmallPicture) {
        PlainPixels<Format8>().read(reader, packed, 0);
    } else {
        expandBytes(reader, width, packed);
    }
    Raster raster(size);
    const unsigned mask = (1U << depth) - 1;
    for (int y = 0; y < size.height; ++y) {
        const std::uint8_t* in = packed.data() + static_cast<std::size_t>(y) * width;
        std::uint8_t* out = raster.row(y);
        for (int x = 0; x < size.width; ++x) {
            const int bit = x * depth;
            out[x] = static_cast<std::uint8_t>(in[bit / 8] >> (8 - depth - bit % 8) & mask);
        }
    }
    return raster;
}

}  // namespace

ColorBitmap ColorBitmap::read(std::span<const std::uint8_t> data) {
    constexpr std::uint64_t kMaxPixels = 1U << 24;
    ObjectReader reader(data);
    if (ObjectType{reader.u8()} != ObjectType::Bitmap) {
        throw ProtocolError("The server used an object that is not a picture.");
    }
    const int type = reader.u8();
    Size size = reader.size();
    ++size.width;
    ++size.height;
    ColorBitmap bitmap;
    // A server can send a picture without pixels. Nothing changes on the screen then.
    if (reader.empty()) return bitmap;
    const Codec codec{type >> 4};
    if (codec != Codec::Runs && codec != Codec::Changes) {
        throw ProtocolError("The server used an unknown type of compression.");
    }
    if (size.area() > kMaxPixels) throw LimitError("The server sent a picture that is too large.");

    switch (type & 0xF) {
        case 1:
            bitmap.indexes = readPacked(reader, size, 1);
            break;
        case 2:
            bitmap.indexes = readPacked(reader, size, 4);
            break;
        case 3:
            bitmap.indexes = readPixels<Format8>(reader, size, codec);
            break;
        case 4: {
            auto raster = readPixels<Format15>(reader, size, codec);
            bitmap.colors = ColorRaster(size);
            std::transform(raster.pixels().begin(), raster.pixels().end(),
                           bitmap.colors.pixels().begin(), expandColor);
            break;
        }
        case 5:
            bitmap.colors = readPixels<Format24>(reader, size, codec);
            break;
        default:
            throw ProtocolError("The server used an unknown type of picture.");
    }
    return bitmap;
}

ColorRaster ColorBitmap::paint(std::span<const Pixel, 256> palette) && {
    if (!indexes) return std::move(colors);
    ColorRaster result(indexes->size());
    std::transform(indexes->pixels().begin(), indexes->pixels().end(), result.pixels().begin(),
                   [&](std::uint8_t index) { return palette[index]; });
    return result;
}

}  // namespace solidvnc::ica
