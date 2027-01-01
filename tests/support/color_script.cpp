// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The compression here is the opposite of src/ica/color_bitmap.cpp.
// docs/thinwire.md describes the format.
#include "color_script.h"

#include <algorithm>
#include <iterator>
#include <span>
#include <utility>
#include <vector>

#include "ica_server.h"

namespace solidvnc::test {

using ica::Bytes;

namespace {

/**
 * Get the low bits of a number, which can be negative.
 * @param value  The number.
 * @param bits   The number of bits.
 */
constexpr int low(int value, int bits) { return value & ((1 << bits) - 1); }

/**
 * Tell if a signed number is not too large.
 * @param value  The number.
 * @param bits   The available bits.
 */
constexpr bool fits(int value, int bits) {
    return value >= -(1 << (bits - 1)) && value < 1 << (bits - 1);
}

/**
 * Change a color to 15 bits.
 * @param color  The color.
 */
constexpr std::uint32_t reduceColor(Pixel color) {
    return (color >> 9 & 0x7C00) | (color >> 6 & 0x3E0) | (color >> 3 & 0x1F);
}

}  // namespace

// --- Numbers ---

ColorScript& ColorScript::variable(std::uint32_t value) {
    for (; value >= 0x80; value >>= 7) bytes({static_cast<int>(value & 0x7F) | 0x80});
    return bytes({static_cast<int>(value)});
}

ColorScript& ColorScript::distance(Point distance) {
    const auto [x, y] = distance;
    if (fits(x, 5) && y == 0) return bytes({low(x, 5)});
    if (x == 0 && fits(y, 5)) return bytes({0x20 | low(y, 5)});
    if (fits(x, 5) && fits(y, 8)) return bytes({0x40 | low(x, 5), y});
    if (fits(x, 8) && fits(y, 5)) return bytes({0x60 | low(y, 5), x});
    if (fits(x, 16) && fits(y, 14)) return bytes({0x80 | low(y >> 8, 6), y, x >> 8, x});
    return bytes({0xC0 | low(y >> 24, 6), y >> 16, y >> 8, y, x >> 24, x >> 16, x >> 8, x});
}

ColorScript& ColorScript::position(Point position) {
    const auto [x, y] = position;
    if (x < 8 && y < 8) return bytes({x | y << 3});
    if (x < 0x100 && y < 0x40) return bytes({0x40 | y, x});
    if (x < 0x10000 && y < 0x4000) return bytes({0x80 | y >> 8, y, x >> 8, x});
    return bytes({0xC0 | y >> 24, y >> 16, y >> 8, y, x >> 24, x >> 16, x >> 8, x});
}

ColorScript& ColorScript::at(Point point) {
    const Point last = std::exchange(last_[surface_], point);
    return distance({point.x - last.x, point.y - last.y});
}

ColorScript& ColorScript::area(const Rect& area) {
    return at({area.x, area.y}).size({area.width, area.height});
}

ColorScript& ColorScript::part(const Rect& part) {
    return position({part.x, part.y}).size({part.width, part.height});
}

ColorScript& ColorScript::color(Pixel color) {
    if (bits_ == 15) return number(reduceColor(color), 2);
    return bytes({static_cast<int>(color >> 16), static_cast<int>(color >> 8),
                  static_cast<int>(color)});
}

// --- Commands ---

ColorScript& ColorScript::screen(Size size, int bits) {
    constexpr int kVersion = 3;
    constexpr int kMore = 2;  // The number of bytes that only newer clients know.
    bits_ = bits;
    next_ = 0;
    surface_ = 0;
    last_.clear();
    letters_.clear();
    bytes({0x90, kVersion}).number(0x12345678, 4).bytes({bits == 15 ? 4 : 5}).ColorScript::size(size);
    variable(20).variable(8).variable(1 << 18).variable(0).variable(1);
    return number(kMore, 2).number(20, 2).bytes({0, 0});
}

std::uint16_t ColorScript::object(const Bytes& object) {
    bytes({0xA6}).variable(static_cast<std::uint32_t>(object.size())).bytes(object);
    return next_++;
}

ColorScript& ColorScript::surface(std::uint32_t number, std::optional<Size> size) {
    surface_ = number;
    if (!size) return bytes({0xB6}).variable(number);
    last_[number] = {};
    return bytes({0xB4}).variable(number).ColorScript::size(*size);
}

ColorScript& ColorScript::fill(const Rect& target, Pixel color) {
    return bytes({0x9D}).ColorScript::color(color).area(target);
}

ColorScript& ColorScript::picture(const Bytes& picture, Point at) {
    const std::uint16_t name = object(picture);
    return bytes({0xA1}).number(name, 2).ColorScript::at(at);
}

ColorScript& ColorScript::text(std::string_view text, Point at, Pixel color) {
    for (const char letter : text) {
        if (letters_.contains(letter)) continue;
        ColorScript glyph;
        glyph.bytes({2}).size({7, 7}).distance({0, 0}).distance({0, 0}).bytes(testLetter(letter));
        letters_[letter] = object(glyph.data());
    }
    bytes({0x99}).ColorScript::color(color);
    const int count = static_cast<int>(text.size());
    bytes({0xA4}).area({at.x, at.y, count * 8, 8}).bytes({count - 1}).ColorScript::at(at);
    for (const char letter : text) number(letters_[letter], 2);
    return *this;
}

// --- Pictures ---

namespace {

/**
 * Add a length that does not fit in the first byte of a command.
 * @param out     Receives the bytes.
 * @param length  The length.
 */
void putLongLength(ColorScript& out, std::size_t length) {
    const auto value = static_cast<std::uint32_t>(length);
    if (value < 0xFF) {
        out.number(value, 1);
    } else if (value < 0xFFFF) {
        out.number(0xFF, 1).number(value, 2);
    } else {
        out.number(0xFF, 1).number(0xFFFF, 2).number(value, 4);
    }
}

/**
 * Add a command for a picture with 8 or more bits for each pixel.
 * @param out     Receives the bytes.
 * @param flags   The two highest bits.
 * @param pixels  The number of pixels before the run.
 * @param run     The length of the run. It is 1 or more.
 */
void putCommand(ColorScript& out, int flags, std::size_t pixels, std::size_t run) {
    /** The codes for one value of a length. The last code has the other length after it. */
    struct Group {
        int first, last;
    };
    constexpr Group kRuns[] = {{0, 23}, {24, 35}, {36, 41}};    // For 0, 1 and 2 pixels.
    constexpr Group kPixels[] = {{42, 53}, {54, 59}, {60, 62}};  // For runs of 1, 2 and 3.
    constexpr int kTwoLengths = 63;
    const std::size_t rest = run - 1;
    const bool fewPixels = pixels < std::size(kRuns);
    if (!fewPixels && rest >= std::size(kPixels)) {
        out.bytes({flags | kTwoLengths});
        putLongLength(out, pixels);
        return putLongLength(out, rest);
    }
    const Group group = fewPixels ? kRuns[pixels] : kPixels[rest];
    const std::size_t length = fewPixels ? rest : pixels;
    const std::size_t code = length - (fewPixels ? 0 : std::size(kRuns));
    if (code < static_cast<std::size_t>(group.last - group.first)) {
        out.bytes({flags | (group.first + static_cast<int>(code))});
    } else {
        out.bytes({flags | group.last});
        putLongLength(out, length);
    }
}

/** A part of a picture: some pixels, then a run. */
struct Section {
    std::size_t pixels = 0;
    std::size_t run = 0;
    bool copy = false;  ///< The run is a copy of the row above it.
};

/**
 * Find the next section.
 * @param pixels  The picture.
 * @param width   The number of pixels in each row.
 * @param at      The first pixel of the section.
 */
template <class Value>
Section findSection(std::span<const Value> pixels, std::size_t width, std::size_t at) {
    constexpr std::size_t kShortest = 2;  // A shorter run does not make the data smaller.
    /** Count the pixels that are the same as the pixels at a distance before them. */
    const auto count = [&](std::size_t start, std::size_t distance) {
        std::size_t end = start;
        while (end < pixels.size() && pixels[end] == (end < distance ? 0 : pixels[end - distance])) ++end;
        return end - start;
    };
    for (std::size_t i = at; i < pixels.size(); ++i) {
        const std::size_t same = count(i, 1);
        const std::size_t above = count(i, width);
        // A run of one color continues the last pixel. Only the other type can be at the start.
        const bool copy = above > same;
        if (std::max(same, above) >= kShortest) return {i - at, copy ? above : same, copy};
    }
    return {pixels.size() - at, 1, false};
}

/** Writes pixels without compression. */
template <class Value>
struct PlainWriter {
    int bytes;  ///< The bytes for each pixel.

    /**
     * Write pixels.
     * @param out     Receives the bytes.
     * @param pixels  The pixels.
     */
    void write(ColorScript& out, std::span<const Value> pixels, std::uint32_t) {
        for (const Value pixel : pixels) out.number(pixel, bytes);
    }
};

/** Writes pixels as positions in a color table, or as differences. */
class ChangeWriter {
public:
    /**
     * Make a writer.
     * @param bits    The bits for each pixel: 15 or 24.
     */
    explicit ChangeWriter(int bits) : channel_(bits / 3) {}

    /**
     * Write pixels.
     * @param out     Receives the bytes.
     * @param pixels  The pixels.
     * @param last    The pixel before them.
     */
    void write(ColorScript& out, std::span<const std::uint32_t> pixels, std::uint32_t last) {
        const bool changes = balance_ > 0;
        for (const std::uint32_t pixel : pixels) {
            if (changes) {
                writeChange(out, pixel, std::exchange(last, pixel));
            } else {
                writeColor(out, pixel);
            }
        }
    }

private:
    /**
     * Write a color with the color table. The writer uses a color of the
     * first table only after the picture has the color one time.
     * @param out    Receives the bytes.
     * @param color  The color.
     */
    void writeColor(ColorScript& out, std::uint32_t color) {
        const std::uint32_t mixed = channel_ == 5
                                        ? color ^ color >> 4 ^ color >> 7 ^ color >> 13
                                        : color ^ color >> 5 ^ color >> 11 ^ color >> 15 ^ color >> 20;
        const std::uint32_t pair = (mixed & 0x3F) * 2;
        auto& [first, second] = table_[pair / 2];
        if (first == color || second == color) {
            out.number(first == color ? pair : pair + 1, 1);
            --balance_;
            if (first != color) std::swap(first, second);
            return;
        }
        ++balance_;
        second = std::exchange(first, color);
        if (channel_ == 5) {
            out.number(0x80 | color >> 8, 1).number(color, 1);
        } else {
            out.number(0x80, 1).number(color, 3);
        }
    }

    /**
     * Write the difference from the last color in the shortest format.
     * @param out    Receives the bytes.
     * @param color  The color.
     * @param last   The last color.
     */
    void writeChange(ColorScript& out, std::uint32_t color, std::uint32_t last) {
        const std::uint32_t maximum = (1U << channel_) - 1;
        const std::uint32_t total = color - last;
        /** Get the code for a part of the color. The low bit of a code is the sign. */
        const auto code = [&](int shift) {
            const std::uint32_t value = total >> shift & maximum;
            return value > maximum / 2 ? (maximum - value) << 1 | 1 : value << 1;
        };
        const std::uint32_t red = code(2 * channel_);
        const std::uint32_t green = code(channel_);
        const std::uint32_t blue = code(0);
        const std::uint32_t largest = std::max({red, green, blue});
        if (channel_ == 5) {
            if (red < 4 && green < 8 && blue < 4) {
                ++balance_;
                out.number(green << 4 | red << 2 | blue, 1);
            } else {
                --balance_;
                out.number(0x80 | blue << 2 | green >> 3, 1).number(red << 3 | (green & 7), 1);
            }
        } else if (largest < 4) {
            balance_ += 2;
            out.number(0x80 | red << 4 | green << 2 | blue, 1);
        } else if (largest < 32) {
            ++balance_;
            out.number((green & 0x18) << 2 | blue, 1).number(red << 3 | (green & 7), 1);
        } else if (largest < 128) {
            --balance_;
            out.number(0xC0 | blue >> 2, 1);
            out.number(red << 9 | (blue & 2) << 7 | green << 1 | (blue & 1), 2);
        } else {
            balance_ -= 2;
            out.number(0xE0, 1).number(red << 16 | green << 8 | blue, 3);
        }
    }

    static constexpr std::uint32_t kUnknown = ~0U;  ///< A table entry that the writer does not use.

    int channel_;  ///< The bits for each of red, green and blue.
    int balance_ = -10;
    std::array<std::pair<std::uint32_t, std::uint32_t>, 64> table_ = [] {
        std::array<std::pair<std::uint32_t, std::uint32_t>, 64> table;
        table.fill({kUnknown, kUnknown});
        return table;
    }();
};

/**
 * Compress a picture with 8 or more bits for each pixel.
 * @param out     Receives the bytes.
 * @param pixels  The picture.
 * @param width   The number of pixels in each row.
 * @param writer  Writes the pixels that are not in a run.
 */
template <class Value, class Writer>
void compressPixels(ColorScript& out, std::span<const Value> pixels, std::size_t width,
                    Writer writer) {
    constexpr int kNewColors = 0x40;
    constexpr int kCopy = 0x80;
    for (std::size_t at = 0; at < pixels.size();) {
        const Section section = findSection(pixels, width, at);
        putCommand(out, kNewColors | (section.copy ? kCopy : 0), section.pixels, section.run);
        writer.write(out, pixels.subspan(at, section.pixels), at == 0 ? 0 : pixels[at - 1]);
        at += section.pixels + section.run;
    }
}

/**
 * Compress the bytes of a picture with less than 8 bits for each pixel.
 * @param out    Receives the bytes.
 * @param data   The bytes.
 * @param width  The number of bytes in each row.
 */
void compressBytes(ColorScript& out, std::span<const std::uint8_t> data, std::size_t width) {
    for (std::size_t at = 0; at < data.size();) {
        const Section section = findSection(data, width, at);
        const std::size_t run = section.run - 1;
        out.bytes({(section.copy ? 0x80 : 0) | static_cast<int>(std::min<std::size_t>(section.pixels, 7)) << 4 |
                   static_cast<int>(std::min<std::size_t>(run, 15))});
        if (section.pixels >= 7) putLongLength(out, section.pixels);
        if (run >= 15) putLongLength(out, run);
        out.bytes(data.subspan(at, section.pixels));
        at += section.pixels + section.run;
    }
}

/**
 * Start a picture object.
 * @param codec   The number of the compression.
 * @param format  The number of the pixel format.
 * @param size    The size.
 */
ColorScript startPicture(int codec, int format, Size size) {
    ColorScript object;
    object.bytes({1, codec << 4 | format}).size({size.width - 1, size.height - 1});
    return object;
}

/** The server does not compress a picture with less bytes. */
constexpr std::size_t kSmallPicture = 32;

}  // namespace

Bytes encodePicture(const ica::ColorRaster& picture, int bits, ColorCodec codec) {
    const Size size = picture.size();
    const auto width = static_cast<std::size_t>(size.width);
    ColorScript object = startPicture(static_cast<int>(codec), bits == 15 ? 4 : 5, size);
    std::vector<std::uint32_t> pixels(picture.row(0), picture.row(0) + size.area());
    if (bits == 15) std::transform(pixels.begin(), pixels.end(), pixels.begin(), reduceColor);
    const std::span<const std::uint32_t> all(pixels);
    PlainWriter<std::uint32_t> plain{(bits + 7) / 8};
    if (all.size() * static_cast<std::size_t>(plain.bytes) < kSmallPicture) {
        plain.write(object, all, 0);
    } else if (codec == ColorCodec::Runs) {
        compressPixels(object, all, width, plain);
    } else {
        compressPixels(object, all, width, ChangeWriter(bits));
    }
    return object.data();
}

Bytes encodePicture(const ica::Raster& picture, int depth) {
    const Size size = picture.size();
    ColorScript object = startPicture(1, depth == 1 ? 1 : depth == 4 ? 2 : 3, size);
    const int width = (size.width * depth + 7) / 8;
    Bytes packed(static_cast<std::size_t>(width * size.height));
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            const int bit = x * depth;
            packed[static_cast<std::size_t>(y * width + bit / 8)] |=
                static_cast<std::uint8_t>(picture.row(y)[x] << (8 - depth - bit % 8));
        }
    }
    const std::span<const std::uint8_t> all(packed);
    if (all.size() < kSmallPicture) {
        object.bytes(all);
    } else if (depth == 8) {
        compressPixels(object, all, static_cast<std::size_t>(width), PlainWriter<std::uint8_t>{1});
    } else {
        compressBytes(object, all, static_cast<std::size_t>(width));
    }
    return object.data();
}

// --- All of the commands ---

ColorScript drawEachColorCommand(Size size, int bits) {
    ColorScript script;
    script.screen(size, bits);
    const Rect screen{0, 0, size.width, size.height};

    // Areas with a color, with an operation, and with a pattern.
    script.fill(screen, 0x3366CC).bytes({0x9C}).area({5, 5, 20, 20});
    script.bytes({0x9F}).color(0x00FF00).area({50, 5, 20, 20}).bytes({0x9E}).area({55, 9, 3, 3});
    script.bytes({0xA3, 0x55}).area({10, 10, 30, 30});
    script.bytes({0x96}).color(0x123456).bytes({0xA3, 0x5A}).area({70, 0, 30, 60});
    ica::Raster mask({16, 32});
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 16; ++x) mask.row(y)[x] = static_cast<std::uint8_t>((x / 3 + y / 5) % 2);
    }
    const std::uint16_t masks = script.object(encodePicture(mask, 1));
    const std::uint16_t palette = script.object({3, 2, 9, 9, 9, 200, 100, 0, 0, 100, 200});
    script.bytes({0x97, 3}).number(palette, 2).number(masks, 2).position({3, 2});
    script.bytes({0xA3, 0xF0}).area({20, 20, 50, 30});

    // The clip area, and a copy of an area.
    ColorScript rectangles;
    rectangles.bytes({5}).size({40, 10}).variable(0).distance({5, 10}).size({60, 40});
    const std::uint16_t clip = script.object(rectangles.data());
    script.bytes({0x95}).at({10, 5}).number(clip, 2);
    script.bytes({0xA2, 0xCC}).area({0, 0, 80, 50}).at({4, 9});
    script.bytes({0x94}).area({2, 2, 90, 50}).text("Hello", {10, 30}, 0xFFFFFF);
    script.bytes({0x93, 0x98, 0x9A}).color(0x808080).text("Hello, hello", {2, 48}, 0xFF0000);

    // Pictures with each format.
    ica::ColorRaster photo({40, 20});
    ica::Raster numbers({40, 20});
    for (int y = 0; y < 20; ++y) {
        for (int x = 0; x < 40; ++x) {
            photo.row(y)[x] = static_cast<Pixel>(x < 9 ? 0xFFFFFF : x * 0x050301 + y * y * 0x0201);
            numbers.row(y)[x] = static_cast<std::uint8_t>(x / 5 + y / 3);
        }
    }
    for (const ColorCodec codec : {ColorCodec::Runs, ColorCodec::Changes}) {
        script.picture(encodePicture(photo, bits, codec), {static_cast<int>(codec) * 30, 20});
    }
    ica::Bytes map{4, 15};
    for (int i = 0; i < 16; ++i) map.push_back(static_cast<std::uint8_t>(i % 3));
    script.bytes({0x9B, 0}).number(palette, 2);
    const std::uint16_t colors = script.object(map);
    for (const int depth : {4, 8}) {
        const std::uint16_t name = script.object(encodePicture(numbers, depth));
        script.bytes({0xA3, 0xE2, 3}).number(colors, 2).number(name, 2).part({2, 2, 30, 10}).at({50, depth});
        script.bytes({0xA0}).part({1, 1, 9, 9}).number(name, 2).at({0, 50});
    }

    // The pointer with masks only, and with colors.
    script.bytes({0x91, 1}).position({1, 2}).number(masks, 2).bytes({0x92, 0xBC});
    ica::ColorRaster arrow({16, 32});
    const std::uint16_t colorArrow = script.object(encodePicture(arrow, bits, ColorCodec::Runs));
    script.bytes({0x91, 0}).position({1, 2}).bytes({0}).number(colorArrow, 2).number(masks, 2);

    // Lines in the main directions, and lines between points.
    const std::uint16_t steps =
        script.object({0, 1, 0, 1, 0x80 | 20, 0x40 | 3, 5, 0, 0x80 | 0x40, 0x85, 0x01});
    const std::uint16_t points =
        script.object(ColorScript().bytes({1}).number(1, 2).distance({60, 21}).distance({-30, 30}).data());
    script.bytes({0xA5, 0x18}).color(0xFFFF00).bytes({13}).at({9, 9}).number(steps, 2);
    script.bytes({0xA5, 0x09, 6}).at({2, 2}).number(points, 2);

    // Kept areas, and a hidden surface.
    script.bytes({0xB1, 1}).area({0, 0, 30, 30}).fill({0, 0, 30, 30}, 0).bytes({0xB2, 1});
    script.bytes({0xB1, 2}).area({0, 0, 30, 30}).bytes({0xB3, 2});
    script.surface(200, Size{30, 30}).fill({0, 0, 30, 30}, 0xFF00FF).surface(0);
    script.bytes({0xA3, 0xCC, 6}).number(200, 2).part({3, 3, 20, 20}).at({70, 30});
    script.bytes({0xA3, 0x66, 4}).number(0, 2).at({5, 5}).bytes({0xB5}).variable(200);

    // An object in two parts, and the objects that stay after a purge.
    const Bytes large = encodePicture(photo, bits, ColorCodec::Runs);
    const std::span<const std::uint8_t> all(large);
    const std::uint16_t divided = script.object(Bytes(all.begin(), all.begin() + 50));
    script.bytes({0xA8}).variable(static_cast<std::uint32_t>(all.size() - 50)).bytes(all.subspan(50));
    script.bytes({0xA1}).number(divided, 2).at({40, 30}).bytes({0xAD}).variable(3).bytes({5});

    // The other commands.
    script.bytes({0xAE, 7, 0, 0xAF, 7, 0, 0xB0}).bytes(Bytes(20, 1)).bytes({0xBE, 0});
    return script;
}

}  // namespace solidvnc::test
