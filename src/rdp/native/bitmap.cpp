// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "bitmap.h"

#include <algorithm>
#include <cstring>

namespace solidvnc::rdp {
namespace {

/** Stop because of data that is not correct. */
[[noreturn]] void fail() { throw ProtocolError("A picture of the RDP server is not correct."); }

/**
 * Read a color number.
 * @tparam Bytes  The number of bytes, from 1 to 4.
 * @param p       The bytes.
 */
template <int Bytes>
std::uint32_t readColor(const std::uint8_t* p) {
    std::uint32_t value = p[0];
    if constexpr (Bytes > 1) value |= std::uint32_t{p[1]} << 8;
    if constexpr (Bytes > 2) value |= std::uint32_t{p[2]} << 16;
    return value;
}

/**
 * Do an action with the number of bytes as a constant.
 * @param colorBits  The number of bits of a pixel.
 * @param action     A template function that gets the number of bytes.
 */
template <class Action>
void withPixelBytes(int colorBits, Action action) {
    switch (bytesPerPixel(colorBits)) {
        case 1: return action.template operator()<1>();
        case 2: return action.template operator()<2>();
        case 3: return action.template operator()<3>();
        default: return action.template operator()<4>();
    }
}

/**
 * Decodes "interleaved run length encoding" (MS-RDPBCGR 2.2.9.1.1.3.1.2.4).
 *
 * The rows come from the bottom to the top. Most commands refer to the row
 * before, and the row before the first one is black.
 * @tparam PixelBytes  The number of bytes of a color number.
 */
template <int PixelBytes>
class RunLengthDecoder {
public:
    /**
     * Prepare the decoder.
     * @param data   The compressed data.
     * @param out    Receives the color numbers, in the sequence of the data.
     * @param width  The width of a row.
     * @param white  The color number of white.
     */
    RunLengthDecoder(ByteView data, std::vector<std::uint32_t>& out, std::size_t width,
                     std::uint32_t white)
        : in_(data), out_(out), width_(width), white_(white), foreground_(white) {}

    /** Decode all of the data. */
    void decode() {
        bool afterBackground = false;
        bool firstRow = true;
        while (position_ < out_.size() && in_.left() > 0) {
            if (firstRow && position_ >= width_) {
                firstRow = false;
                afterBackground = false;
            }
            const Command command = readCommand();
            if (command.setForeground) foreground_ = color();
            switch (command.type) {
                case Type::Background: background(command.length, afterBackground); break;
                case Type::Foreground: mix(command.length, [] { return true; }); break;
                case Type::Mask: mask(command.length); break;
                case Type::Color: {
                    const std::uint32_t value = color();
                    std::fill_n(reserve(command.length), command.length, value);
                    break;
                }
                case Type::Copy: copy(command.length); break;
                case Type::Pairs: {
                    const std::uint32_t first = color();
                    const std::uint32_t second = color();
                    std::uint32_t* const to = reserve(command.length * 2);
                    for (std::size_t i = 0; i < command.length; ++i) {
                        to[2 * i] = first;
                        to[2 * i + 1] = second;
                    }
                    break;
                }
                case Type::FixedMask:
                    maskByte(command.fixed, 8);
                    break;
                case Type::White: *reserve(1) = white_; break;
                case Type::Black: *reserve(1) = 0; break;
            }
            afterBackground = command.type == Type::Background;
        }
        if (position_ != out_.size()) fail();
    }

private:
    /** What a command draws. */
    enum class Type { Background, Foreground, Mask, Color, Copy, Pairs, FixedMask, White, Black };

    /** One command. */
    struct Command {
        Type type = Type::Background;
        std::size_t length = 0;      ///< The number of pixels, or of pairs.
        bool setForeground = false;  ///< A new foreground color follows.
        std::uint8_t fixed = 0;      ///< The mask of Type::FixedMask.
    };

    /** Read the type and the length of a command. */
    Command readCommand() {
        const std::uint8_t code = in_.u8();
        if (code >= 0xF0) return readLongCommand(code);
        constexpr Type kTypes[] = {Type::Background, Type::Foreground, Type::Mask, Type::Color,
                                   Type::Copy};
        Command command;
        std::size_t largest = 0;  // The short length has values up to this one.
        if (code < 0xC0) {
            if (code >> 5 > 4) fail();
            command.type = kTypes[code >> 5];
            largest = 31;
        } else {
            constexpr Type kShort[] = {Type::Foreground, Type::Mask, Type::Pairs};
            command.type = kShort[(code >> 4) - 0xC];
            command.setForeground = command.type != Type::Pairs;
            largest = 15;
        }
        command.length = code & largest;
        if (command.type == Type::Mask) {
            command.length = command.length ? command.length * 8 : std::size_t{in_.u8()} + 1;
        } else if (command.length == 0) {
            command.length = in_.u8() + largest + 1;
        }
        return command;
    }

    /**
     * Read a command that has its type in the full byte.
     * @param code  The byte.
     */
    Command readLongCommand(std::uint8_t code) {
        switch (code) {
            case 0xF0: return {Type::Background, in_.u16()};
            case 0xF1: return {Type::Foreground, in_.u16()};
            case 0xF2: return {Type::Mask, in_.u16()};
            case 0xF3: return {Type::Color, in_.u16()};
            case 0xF4: return {Type::Copy, in_.u16()};
            case 0xF6: return {Type::Foreground, in_.u16(), true};
            case 0xF7: return {Type::Mask, in_.u16(), true};
            case 0xF8: return {Type::Pairs, in_.u16()};
            case 0xF9: return {Type::FixedMask, 8, false, 0x03};
            case 0xFA: return {Type::FixedMask, 8, false, 0x05};
            case 0xFD: return {Type::White};
            case 0xFE: return {Type::Black};
            default: fail();
        }
    }

    /** Read a color number. */
    std::uint32_t color() { return readColor<PixelBytes>(in_.take(PixelBytes).data()); }

    /**
     * Get the place for the next pixels, and go to the end of them.
     * @param count  The number of pixels.
     */
    std::uint32_t* reserve(std::size_t count) {
        if (count > out_.size() - position_) fail();
        std::uint32_t* const place = out_.data() + position_;
        position_ += count;
        return place;
    }

    /**
     * Draw pixels from the row before. Some of them get the foreground color.
     * @param count     The number of pixels.
     * @param selected  Tells for each pixel if it gets the color.
     */
    template <class Selected>
    void mix(std::size_t count, Selected selected) {
        const std::size_t start = position_;
        std::uint32_t* const to = reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint32_t above = start + i < width_ ? 0 : out_[start + i - width_];
            to[i] = selected() ? above ^ foreground_ : above;
        }
    }

    /**
     * Copy pixels from the row before.
     * @param count   The number of pixels.
     * @param second  The command before did the same. The first pixel then
     *                divides the two, and has the foreground color.
     */
    void background(std::size_t count, bool second) {
        if (second && count > 0) {
            mix(1, [] { return true; });
            --count;
        }
        mix(count, [] { return false; });
    }

    /**
     * Use one mask.
     * @param bits   The mask. The lowest bit is the first pixel.
     * @param count  The number of pixels, with a maximum of 8.
     */
    void maskByte(std::uint32_t bits, std::size_t count) {
        mix(count, [&bits] {
            const bool set = (bits & 1) != 0;
            bits >>= 1;
            return set;
        });
    }

    /**
     * Use masks from the data.
     * @param count  The number of pixels.
     */
    void mask(std::size_t count) {
        for (; count > 0; count -= std::min<std::size_t>(count, 8)) {
            maskByte(in_.u8(), std::min<std::size_t>(count, 8));
        }
    }

    /**
     * Copy color numbers from the data.
     * @param count  The number of pixels.
     */
    void copy(std::size_t count) {
        const ByteView colors = in_.take(count * PixelBytes);
        std::uint32_t* const to = reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            to[i] = readColor<PixelBytes>(colors.data() + i * PixelBytes);
        }
    }

    PduReader in_;
    std::vector<std::uint32_t>& out_;
    std::size_t position_ = 0;
    std::size_t width_;
    std::uint32_t white_;
    std::uint32_t foreground_;
};

/**
 * Decode one plane with run lengths (MS-RDPEGDI 2.2.2.5.1).
 * @param in     The data.
 * @param plane  Receives the values.
 * @param size   The size of the plane.
 */
void expandPlane(PduReader& in, std::uint8_t* plane, Size size) {
    const auto width = static_cast<std::size_t>(size.width);
    for (int y = 0; y < size.height; ++y) {
        std::uint8_t* const row = plane + static_cast<std::size_t>(y) * width;
        const std::uint8_t* const above = y > 0 ? row - width : nullptr;
        std::uint8_t last = 0;  // The value, or the difference from the row above.
        std::size_t x = 0;
        /** Use the last value for some pixels. */
        const auto repeat = [&](std::size_t count) {
            if (!above) {
                std::memset(row + x, last, count);
            } else if (last == 0) {
                std::memcpy(row + x, above + x, count);
            } else {
                for (std::size_t i = x; i < x + count; ++i) {
                    row[i] = static_cast<std::uint8_t>(above[i] + last);
                }
            }
            x += count;
        };
        while (x < width) {
            const std::uint8_t control = in.u8();
            std::size_t run = control & 15;
            std::size_t values = control >> 4;
            if (run == 1 || run == 2) {  // A long run without values.
                run = run * 16 + values;
                values = 0;
            }
            if (run + values == 0 || run + values > width - x) fail();
            for (const std::uint8_t value : in.take(values)) {
                if (!above) {
                    row[x++] = last = value;
                    continue;
                }
                // The lowest bit of a difference is its sign.
                last = static_cast<std::uint8_t>(value >> 1 ^ -(value & 1));
                row[x] = static_cast<std::uint8_t>(above[x] + last);
                ++x;
            }
            repeat(run);
        }
    }
}

/**
 * Decode the planar method, which has the colors one after the other.
 * @param bitmap  The bitmap.
 * @param plane   Memory for one plane.
 * @param pixels  Receives the pixels, with the bottom row first.
 */
void decodePlanar(const Bitmap& bitmap, std::vector<std::uint8_t>& plane,
                  std::vector<Pixel>& pixels) {
    constexpr int kOtherColors = 0x0F;  ///< Less colors, which the client did not permit.
    constexpr int kRunLengths = 0x10;
    constexpr int kNoAlpha = 0x20;
    PduReader in(bitmap.data);
    const std::uint8_t format = in.u8();
    if (format & kOtherColors) fail();
    plane.resize(pixels.size());
    std::fill(pixels.begin(), pixels.end(), 0);
    for (int shift = format & kNoAlpha ? 16 : 24; shift >= 0; shift -= 8) {
        const std::uint8_t* values = plane.data();
        if (format & kRunLengths) {
            expandPlane(in, plane.data(), bitmap.size);
        } else {
            values = in.take(plane.size()).data();
        }
        if (shift == 24) continue;  // The screen has no alpha values.
        for (std::size_t i = 0; i < pixels.size(); ++i) pixels[i] |= Pixel{values[i]} << shift;
    }
}

/**
 * Turn a picture, because its bottom row is the first one.
 * @param pixels  The picture.
 * @param size    Its size.
 */
void turn(std::vector<Pixel>& pixels, Size size) {
    const auto width = static_cast<std::ptrdiff_t>(size.width);
    for (std::ptrdiff_t top = 0, bottom = size.height - 1; top < bottom; ++top, --bottom) {
        const auto row = pixels.begin() + top * width;
        std::swap_ranges(row, row + width, pixels.begin() + bottom * width);
    }
}

}  // namespace

int bytesPerPixel(int colorBits) {
    switch (colorBits) {
        case 8:
        case 15:
        case 16:
        case 24:
        case 32: return (colorBits + 7) / 8;
        default: fail();
    }
}

const std::vector<Pixel>& BitmapDecoder::decode(const Bitmap& bitmap, const Palette& palette) {
    const int bits = bitmap.colorBits;
    static_cast<void>(bytesPerPixel(bits));  // Examine the number before its first use.
    const auto width = static_cast<std::size_t>(bitmap.size.width);
    pixels_.resize(static_cast<std::size_t>(bitmap.size.area()));
    if (pixels_.empty()) return pixels_;
    if (bitmap.compressed && bits == 32) {
        decodePlanar(bitmap, plane_, pixels_);
    } else if (bitmap.compressed) {
        raw_.resize(pixels_.size());
        const std::uint32_t white = (1U << bits) - 1;
        withPixelBytes(bits, [&]<int Bytes>() {
            RunLengthDecoder<Bytes>(bitmap.data, raw_, width, white).decode();
        });
        std::transform(raw_.begin(), raw_.end(), pixels_.begin(),
                       [&](std::uint32_t value) { return toPixel(value, bits, palette); });
    } else {
        withPixelBytes(bits, [&]<int Bytes>() {
            const std::size_t stride = (width * Bytes + 3) / 4 * 4;
            PduReader in(bitmap.data);
            for (std::size_t start = 0; start < pixels_.size(); start += width) {
                const std::uint8_t* const row = in.take(stride).data();
                for (std::size_t x = 0; x < width; ++x) {
                    pixels_[start + x] = toPixel(readColor<Bytes>(row + x * Bytes), bits, palette);
                }
            }
        });
    }
    turn(pixels_, bitmap.size);
    return pixels_;
}

}  // namespace solidvnc::rdp
