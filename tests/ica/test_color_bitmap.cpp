// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Tests for the pictures, the numbers, the lines and the memory of the
// full-color format.
#include <doctest/doctest.h>

#include <algorithm>

#include "color_bitmap.h"
#include "color_script.h"
#include "object_ring.h"
#include "solidvnc/base/recording.h"
#include "pixel_line.h"
#include "screens.h"
#include "solidvnc/base/error.h"

using namespace solidvnc;
using namespace solidvnc::ica;
using namespace solidvnc::test;

namespace {

/**
 * Read a picture from its data.
 * @param parts  The properties, and then the data after the size.
 */
ColorBitmap readBitmap(int type, Size size, std::initializer_list<int> data) {
    return ColorBitmap::read(
        ColorScript().bytes({1, type}).size({size.width - 1, size.height - 1}).bytes(data).data());
}

/** Make a palette in which each color is its number. */
std::array<Pixel, 256> numbersAsColors() {
    std::array<Pixel, 256> palette;
    for (Pixel i = 0; i < palette.size(); ++i) palette[i] = i;
    return palette;
}

/**
 * Change a screen to a picture of the format.
 * @param screen  The screen.
 */
ColorRaster toRaster(const Framebuffer& screen) {
    ColorRaster raster(screen.size());
    for (int y = 0; y < screen.size().height; ++y) {
        std::copy_n(screen.row(y), screen.size().width, raster.row(y));
    }
    return raster;
}

}  // namespace

TEST_CASE("The pictures of the full-color format are correct after the compression") {
    constexpr Size kSize{300, 90};
    const Framebuffer screens[] = {textScreen(kSize), photoScreen(kSize), gradientScreen(kSize),
                                   blockScreen(kSize, 5, 1), blockScreen({3, 2}, 2, 2)};
    for (const Framebuffer& screen : screens) {
        CAPTURE(&screen - screens);
        const ColorRaster picture = toRaster(screen);
        for (const ColorCodec codec : {ColorCodec::Runs, ColorCodec::Changes}) {
            CAPTURE(static_cast<int>(codec));
            for (const int bits : {15, 24}) {
                CAPTURE(bits);
                ColorRaster result =
                    ColorBitmap::read(encodePicture(picture, bits, codec)).paint(numbersAsColors());
                REQUIRE(result.size() == picture.size());
                const Pixel mask = bits == 15 ? 0xF8F8F8 : 0xFFFFFF;
                CHECK(std::equal(result.pixels().begin(), result.pixels().end(), picture.row(0),
                                 [&](Pixel a, Pixel b) { return (a & mask) == (b & mask); }));
            }
        }
    }
}

TEST_CASE("The pictures with color numbers are correct after the compression") {
    for (const int depth : {1, 4, 8}) {
        for (const Size size : {Size{5, 3}, Size{203, 70}}) {
            CAPTURE(depth);
            CAPTURE(size.width);
            Raster picture(size);
            for (int y = 0; y < size.height; ++y) {
                for (int x = 0; x < size.width; ++x) {
                    const int value = y % 9 == 0 ? x * y : (x / 20 + y / 10);
                    picture.row(y)[x] = static_cast<std::uint8_t>(value & ((1 << depth) - 1));
                }
            }
            ColorBitmap result = ColorBitmap::read(encodePicture(picture, depth));
            REQUIRE(result.indexes);
            REQUIRE(result.size() == size);
            CHECK(std::equal(result.indexes->pixels().begin(), result.indexes->pixels().end(),
                             picture.row(0)));
        }
    }
}

TEST_CASE("The commands for alternate colors are correct") {
    // Two new colors and a run. Then commands without new colors: each run
    // stops at a pixel with the other color.
    const ColorBitmap runs = readBitmap(0x13, {16, 2}, {
        0x40 | 36, 5, 7,     // 5 7, then a run of 7.
        0x00 | 1,            // A run of 7 7, then 5.
        0x00 | 24,           // One pixel with the other color (7), a run of 7, then 5.
        0x00 | 8,            // A run of 5 x 9, then the other color.
        0x80 | 15,           // 16 copies of the row above it: less pixels are necessary.
    });
    REQUIRE(runs.indexes);
    const Bytes first(runs.indexes->row(0), runs.indexes->row(0) + 16);
    CHECK(first == Bytes{5, 7, 7, 7, 7, 5, 7, 7, 5, 5, 5, 5, 5, 5, 5, 5});
    const Bytes second(runs.indexes->row(1), runs.indexes->row(1) + 16);
    CHECK(second == Bytes{5, 5, 7, 7, 7, 5, 7, 7, 5, 5, 5, 5, 5, 5, 5, 5});

    // The pixel after a copy is different from the one above it.
    const ColorBitmap copies = readBitmap(0x13, {16, 2}, {
        0x40 | 63, 3, 12, 1, 2, 3,  // 1 2 3, then a run of 3 x 13.
        0x80 | 1,                   // Two copies, then the color that is not 3.
        0x40 | 23, 20,              // A run until the end.
    });
    REQUIRE(copies.indexes);
    const Bytes row(copies.indexes->row(1), copies.indexes->row(1) + 4);
    CHECK(row == Bytes{1, 2, 2, 2});
}

TEST_CASE("A picture can have no pixels") {
    CHECK(readBitmap(5, {6, 6}, {}).size() == Size{});
}

TEST_CASE("The decoder refuses incorrect pictures") {
    CHECK_THROWS_AS(ColorBitmap::read(Bytes{}), ProtocolError);
    CHECK_THROWS_AS(ColorBitmap::read(Bytes{2, 0x15, 0, 1}), ProtocolError);
    CHECK_THROWS_AS(readBitmap(0x35, {1, 1}, {1, 2, 3}), ProtocolError);
    CHECK_THROWS_AS(readBitmap(0x16, {1, 1}, {1, 2, 3}), ProtocolError);
    CHECK_THROWS_AS(readBitmap(0x15, {2, 1}, {1, 2, 3}), ProtocolError);
    CHECK_THROWS_AS(readBitmap(0x13, {100, 1}, {0x40 | 36, 1}), ProtocolError);
    CHECK_THROWS_AS(readBitmap(0x15, {60000, 60000}, {1}), LimitError);
}

TEST_CASE("The numbers of the full-color format are correct") {
    for (const int x : {0, 15, -16, 16, -17, 127, -128, 128, 32767, -32768, 1 << 20, -(1 << 20)}) {
        for (const int y : {0, 15, -16, 16, -17, 127, -128, 128, 8191, -8192, 8192, -(1 << 20)}) {
            CAPTURE(x);
            CAPTURE(y);
            const Bytes distance = ColorScript().distance({x, y}).data();
            ObjectReader signedReader(distance);
            const Point result = signedReader.distance();
            CHECK(result.x == x);
            CHECK(result.y == y);
            CHECK(signedReader.empty());
            if (x < 0 || y < 0) continue;
            const Bytes position = ColorScript().position({x, y}).data();
            ObjectReader reader(position);
            const Size size = reader.size();
            CHECK(size == Size{x, y});
            CHECK(reader.empty());
        }
    }
    for (const std::uint32_t value : {0U, 127U, 128U, 300000U, ~0U}) {
        const Bytes data = ColorScript().variable(value).data();
        CHECK(ObjectReader(data).variable() == value);
    }
}

TEST_CASE("The memory for objects replaces the oldest ones") {
    constexpr int kObjects = 200;
    constexpr int kLength = 100;
    ColorScript script;
    for (int i = 0; i < kObjects; ++i) script.variable(kLength).bytes(Bytes(kLength, static_cast<std::uint8_t>(i)));
    Bytes data = script.data();
    ReplayStream stream(data);
    WireReader reader(stream);
    ObjectRing ring(12, 5, kLength);  // 4096 bytes and 32 objects.
    for (int i = 0; i < kObjects; ++i) {
        ring.add(reader);
        // Each object needs 104 bytes. The last 32 objects are available.
        for (int old = std::max(0, i - 31); old <= i; ++old) {
            const auto object = ring.get(static_cast<std::uint32_t>(old));
            REQUIRE(object.size() == kLength);
            REQUIRE(object.front() == old);
            REQUIRE(object.back() == old);
        }
    }
    CHECK_THROWS_AS(ObjectRing(27, 5, 1), LimitError);
    CHECK_THROWS_AS(ObjectRing().get(0), ProtocolError);
}

TEST_CASE("A line has the same pixels in each clip area") {
    for (const Point end : {Point{90, 35}, {-35, 80}, {-70, -20}, {10, -90}, {60, 60}, {40, 0}, {0, -40}}) {
        CAPTURE(end.x);
        CAPTURE(end.y);
        const PixelLine line({0, 0}, {end.x * kPixelSteps, end.y * kPixelSteps});
        CHECK(line.count() == std::max(std::abs(end.x), std::abs(end.y)));
        CHECK(line.at(0).x == 0);
        CHECK(line.at(0).y == 0);
        const Rect bounds = line.bounds();
        for (const Rect& area : {Rect{-20, -20, 40, 40}, {10, 3, 9, 30}, {-60, -60, 30, 90}}) {
            const auto [first, last] = line.within(area);
            for (int i = 0; i < line.count(); ++i) {
                const Point point = line.at(i);
                const Rect pixel{point.x, point.y, 1, 1};
                CHECK_FALSE(pixel.intersect(bounds).empty());
                if (!pixel.intersect(area).empty()) CHECK((i >= first && i < last));
            }
        }
    }
}
