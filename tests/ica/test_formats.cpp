// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Tests for the small parts of the picture decoder.
#include <doctest/doctest.h>

#include "bitmap.h"
#include "canvas.h"
#include "little_endian.h"
#include "object_cache.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/recording.h"
#include "wire_reader.h"

using namespace solidvnc;
using namespace solidvnc::ica;

namespace {

/** A reader and the data that it reads. */
struct Wire {
    /**
     * Make a reader.
     * @param data  The data.
     */
    explicit Wire(Bytes data) : stream(std::move(data)), reader(stream) {}

    ReplayStream stream;
    WireReader reader;
};

/**
 * Calculate a raster operation one bit at a time.
 * @param code     The operation.
 * @param pattern  The pattern.
 * @param source   The source.
 * @param target   The destination.
 */
std::uint8_t slowOperation(int code, int pattern, int source, int target) {
    int result = 0;
    for (int bit = 0; bit < 8; ++bit) {
        const int index = (pattern >> bit & 1) << 2 | (source >> bit & 1) << 1 | (target >> bit & 1);
        result |= (code >> index & 1) << bit;
    }
    return static_cast<std::uint8_t>(result);
}

}  // namespace

TEST_CASE("The canvas does each raster operation") {
    const Brush brush = Brush::solid(0x35);
    Raster source({9, 1});
    for (int code = 0; code < 256; ++code) {
        CAPTURE(code);
        const RasterOp op(static_cast<std::uint8_t>(code));
        Canvas canvas({9, 1});
        for (int x = 0; x < 9; ++x) {
            source.row(0)[x] = static_cast<std::uint8_t>(x * 29);
            canvas.row(0)[x] = static_cast<std::uint8_t>(x * 53 + 7);
        }
        const Canvas before = canvas;
        canvas.draw({0, 0, 9, 1}, op, &brush, &source);
        for (int x = 0; x < 9; ++x) {
            const int expected = slowOperation(code, 0x35, source.row(0)[x], before.row(0)[x]);
            REQUIRE(canvas.row(0)[x] == expected);
            if (!op.usesSource()) REQUIRE(op.combine(0x35, before.row(0)[x]) == expected);
        }
    }
}

TEST_CASE("The canvas ignores the pixels that are not on the screen") {
    Canvas canvas({4, 3});
    const Brush brush = Brush::solid(7);
    canvas.draw({-2, 1, 100, 1}, kCopyPattern, &brush);
    canvas.plot({-1, 0}, kCopyPattern, 7);
    canvas.plot({4, 0}, kCopyPattern, 7);
    canvas.draw({9, 9, 5, 5}, kCopyPattern, &brush);
    CHECK(canvas.takeDamage() == std::vector<Rect>{{0, 1, 4, 1}});
    CHECK(canvas.row(0)[0] == 0);
    CHECK(canvas.row(1)[3] == 7);
    const Raster part = canvas.grab({3, 1, 2, 1});
    CHECK(part.row(0)[0] == 7);
    CHECK(part.row(0)[1] == 0);
}

TEST_CASE("The cache keeps an object until the server uses its block again") {
    ObjectCache cache(8192, BlockSize::Bytes128);
    cache.store(BlockSize::Bytes128, 5, {42, {1, 2, 3}});
    CHECK(cache.load(BlockSize::Bytes128, 5).data == Bytes{1, 2, 3});
    CHECK(cache.load(BlockSize::Bytes128, 5).tag == 42);
    CHECK_THROWS_AS(cache.load(BlockSize::Bytes128, 6), ProtocolError);
    CHECK_THROWS_AS(cache.load(BlockSize::Bytes128, 64), ProtocolError);
    // The second block of 512 bytes does not use the memory of the small block 5, but block 1 does.
    cache.store(BlockSize::Bytes512, 2, {0, {9}});
    CHECK(cache.load(BlockSize::Bytes128, 5).tag == 42);
    cache.store(BlockSize::Bytes512, 1, {0, {9}});
    CHECK_THROWS_AS(cache.load(BlockSize::Bytes128, 5), ProtocolError);
}

TEST_CASE("The cache keeps an object in more than one block") {
    ObjectCache cache(8192, BlockSize::Bytes128);
    Bytes data(5000);
    for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<std::uint8_t>(i / 7);
    const int handles[] = {3, 0, 2};
    cache.store(BlockSize::Bytes2048, handles, {1, data});
    CHECK(cache.load(BlockSize::Bytes2048, 3).data == data);
    CHECK_THROWS_AS(cache.load(BlockSize::Bytes2048, 0), ProtocolError);
    const int few[] = {3, 0};
    CHECK_THROWS_AS(cache.store(BlockSize::Bytes2048, few, {1, data}), ProtocolError);
    const int large[] = {3, 0, 4};
    CHECK_THROWS_AS(cache.store(BlockSize::Bytes2048, large, {1, data}), ProtocolError);
}

TEST_CASE("expandRuns changes each type of run") {
    const Bytes data{1,    0x82, 0x01, 5,    0x82, 0x40, 0x82, 0x81, 0x82,
                     0xFF, 0x82, 0x20, 4,    6,    0x82, 0x60, 0, 0x82};
    // 5 three times, 0 two times, FF three times, the escape byte, 6 four times, and the last byte.
    CHECK(expandRuns(data, 100) ==
          Bytes{1, 5, 5, 5, 0, 0, 0xFF, 0xFF, 0xFF, 0x82, 6, 6, 6, 6, 0x82});
    CHECK_THROWS_AS(expandRuns(data, 14), ProtocolError);
    CHECK_THROWS_AS(expandRuns(Bytes{0x82, 0x01}, 100), ProtocolError);
}

TEST_CASE("unpackPixels reads each format") {
    // Two colors, one bit for each pixel.
    CHECK(unpackPixels(Bytes{7, 9, 0xA0}, 1, 8, 4) == Bytes{9, 7, 9, 7});
    CHECK(unpackPixels(Bytes{0x79, 0xA0}, 1, 4, 2) == Bytes{0x97, 0x97});
    // Four colors, two bits for each pixel.
    CHECK(unpackPixels(Bytes{1, 2, 3, 4, 0x1B}, 2, 8, 4) == Bytes{1, 2, 3, 4});

    Bytes data;
    for (int i = 0; i < 16; ++i) data.push_back(static_cast<std::uint8_t>(100 + i));
    data.push_back(0x0F);
    CHECK(unpackPixels(data, 3, 8, 2) == Bytes{100, 115});

    // The last format: a color, one byte, two bytes, and ten bytes.
    data.resize(14);
    for (const int byte : {0x3E, 0xAB, 0xF1, 0x11, 0x22, 0xF8, 0x01}) {
        data.push_back(static_cast<std::uint8_t>(byte));
    }
    Bytes expected{103, 0xAB, 0x11, 0x22};
    for (std::uint8_t i = 0; i < 10; ++i) {
        data.push_back(i);
        expected.push_back(i);
    }
    CHECK(unpackPixels(data, 4, 8, expected.size()) == expected);

    CHECK_THROWS_AS(unpackPixels(data, 5, 8, 1), ProtocolError);
    CHECK_THROWS_AS(unpackPixels(Bytes{1, 2}, 1, 8, 1), ProtocolError);
}

TEST_CASE("The sizes of rectangles have eight formats") {
    Wire wire({4, 6, 0x85, 0x85, 1, 2, 0x01, 0x03, 0x10, 0x20, 0x31});
    SizeReader sizes;
    CHECK(sizes.read(wire.reader, 1) == Size{1, 5});
    CHECK(sizes.read(wire.reader, 0) == Size{1, 5});
    CHECK(sizes.read(wire.reader, 2) == Size{7, 1});
    CHECK(sizes.read(wire.reader, 3) == Size{3, 6});
    CHECK(sizes.read(wire.reader, 4) == Size{6, 3});
    CHECK(sizes.read(wire.reader, 5) == Size{2, 3});
    CHECK(sizes.read(wire.reader, 6) == Size{258, 2});
    CHECK(sizes.read(wire.reader, 7) == Size{0x310 + 1, 0x120 + 1});
}

TEST_CASE("A clip area has rectangles below and to the right of the others") {
    Bytes data;
    putNumber(data, 1 << 13 | 10 << 2, 2);      // At 10, 5.
    data.insert(data.end(), {5, 19, 1, 0});     // 20 x 2.
    data.push_back(2 << 5 | 1 << 2 | 3);        // One row, left + 1 and right - 1.
    putNumber(data, 3 << 13 | 2 << 10 | 31 << 5 | 2, 2);      // 3 rows, left - 1 and right + 2.
    putNumber(data, 4 << 13 | 9 << 6 | 1 << 3 | 7, 2);        // 10 rows, left + 1 and right - 1.
    putNumber(data, 5 << 13 | 4 << 4 | 1, 2);                 // 5 rows, left + 5 and right - 2.
    data.push_back(0x7E);
    putNumber(data, 6 << 13 | 3 << 7 | 1, 2);                 // 4 to the right, 2 wide.
    putNumber(data, 7 << 13 | 1 << 3, 2);                     // 2 to the right, 10 wide.
    data.push_back(9);
    Wire wire(data);
    CHECK(readClipArea(wire.reader) == std::vector<Rect>{{10, 5, 20, 2},
                                                         {11, 7, 18, 1},
                                                         {10, 8, 21, 3},
                                                         {11, 11, 19, 10},
                                                         {16, 21, 12, 5},
                                                         {32, 21, 2, 5},
                                                         {36, 21, 10, 5}});
}
