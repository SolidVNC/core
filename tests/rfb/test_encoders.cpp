// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>
#include <map>
#include <vector>

#include "damage_map.h"
#include "decoder.h"
#include "encoder.h"
#include "screens.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/rfb/encodings.h"

using namespace solidvnc;
using namespace solidvnc::test;
namespace enc = solidvnc::rfb::encoding;

namespace {

/**
 * Make a pixel format from its values in the protocol.
 * @param values  The 16 bytes of the format.
 */
rfb::PixelFormat makeFormat(std::vector<std::uint8_t> values) {
    values.resize(16);
    ReplayStream stream(values);
    ByteReader reader(stream);
    return rfb::PixelFormat::read(reader);
}

/**
 * Copy an area of a picture.
 * @param picture  The picture.
 * @param area     The area.
 */
std::vector<Pixel> copyArea(const Framebuffer& picture, const Rect& area) {
    std::vector<Pixel> pixels;
    for (int y = area.y; y < area.y + area.height; ++y) {
        const Pixel* row = picture.row(y) + area.x;
        pixels.insert(pixels.end(), row, row + area.width);
    }
    return pixels;
}

/**
 * Encode a picture in blocks, decode it, and compare the pictures.
 * @param number   The encoding number.
 * @param picture  The picture.
 * @param level    The compression level.
 */
void checkEncoder(std::int32_t number, const Framebuffer& picture, int level) {
    const auto encoder = rfb::makeEncoder(number);
    REQUIRE(encoder->encoding() == number);
    const Size size = picture.size();
    const Size block = encoder->maxBlock();
    ByteWriter data;
    std::vector<Rect> areas;
    for (int y = 0; y < size.height; y += block.height) {
        for (int x = 0; x < size.width; x += block.width) {
            const Rect area = Rect{x, y, block.width, block.height}.intersect(
                {0, 0, size.width, size.height});
            areas.push_back(area);
            // A new level in the same stream must not cause a problem.
            encoder->encode({copyArea(picture, area), area.width, area.height}, {},
                            {(level + static_cast<int>(areas.size())) % 10,
                             rfb::kMinWindowLog + static_cast<int>(areas.size()) / 2 % 3},
                            data);
        }
    }
    ReplayStream stream({data.data().begin(), data.data().end()});
    ByteReader reader(stream);
    Framebuffer result;
    result.resize(size);
    for (const auto& decoder : rfb::makeDecoders()) {
        if (decoder->encoding() != number) continue;
        for (const Rect& area : areas) decoder->decode(reader, area, result);
    }
    CHECK(samePicture(result, picture));
    CHECK_THROWS_AS(reader.u8(), ServerClosedError);  // All of the data was used.
}

}  // namespace

TEST_CASE("The decoders read the data of each encoder") {
    std::vector<Framebuffer> pictures;
    for (const int colors : {1, 2, 3, 4, 5, 16, 17, 127, 128, 256, 1000}) {
        pictures.push_back(blockScreen({131, 97}, colors, static_cast<std::uint32_t>(colors)));
    }
    pictures.push_back(textScreen({1100, 200}));
    pictures.push_back(photoScreen({150, 140}));
    pictures.push_back(gradientScreen({150, 90}));
    for (const Size size : {Size{1, 1}, Size{3, 1}, Size{1, 200}, Size{16, 16}, Size{65, 65}}) {
        pictures.push_back(photoScreen(size));
        pictures.push_back(blockScreen(size, 2, 5));
    }
    for (const std::int32_t number : {enc::kRaw, enc::kHextile, enc::kZrle, enc::kTight,
                                      enc::kZstd}) {
        for (std::size_t i = 0; i < pictures.size(); ++i) {
            CAPTURE(number);
            CAPTURE(i);
            checkEncoder(number, pictures[i], static_cast<int>(i));
        }
    }
    CHECK(rfb::makeEncoder(enc::kCursor) == nullptr);
}

TEST_CASE("The pixel formats have the bytes of the protocol") {
    struct Example {
        const char* name;
        std::vector<std::uint8_t> format;  // Bits, depth, big-endian, true color, max, shift.
        std::vector<std::uint8_t> full, compact, tight;
    };
    const Example examples[] = {
        {"0x00RRGGBB, little", {32, 24, 0, 1, 0, 255, 0, 255, 0, 255, 16, 8, 0},
         {0x56, 0x34, 0x12, 0}, {0x56, 0x34, 0x12}, {0x12, 0x34, 0x56}},
        {"0x00RRGGBB, big", {32, 24, 1, 1, 0, 255, 0, 255, 0, 255, 16, 8, 0},
         {0, 0x12, 0x34, 0x56}, {0x12, 0x34, 0x56}, {0x12, 0x34, 0x56}},
        {"0xBBGGRR00, little", {32, 24, 0, 1, 0, 255, 0, 255, 0, 255, 8, 16, 24},
         {0, 0x12, 0x34, 0x56}, {0x12, 0x34, 0x56}, {0x12, 0x34, 0x56}},
        {"0xBBGGRR00, big", {32, 24, 1, 1, 0, 255, 0, 255, 0, 255, 8, 16, 24},
         {0x56, 0x34, 0x12, 0}, {0x56, 0x34, 0x12}, {0x12, 0x34, 0x56}},
        // 0x12, 0x34, 0x56 are 2 of 31, 13 of 63 and 10 of 31.
        {"RGB565, little", {16, 16, 0, 1, 0, 31, 0, 63, 0, 31, 11, 5, 0},
         {0xAA, 0x11}, {0xAA, 0x11}, {0xAA, 0x11}},
        {"RGB565, big", {16, 16, 1, 1, 0, 31, 0, 63, 0, 31, 11, 5, 0},
         {0x11, 0xAA}, {0x11, 0xAA}, {0x11, 0xAA}},
        // 0 of 7, 1 of 7 and 1 of 3.
        {"BGR233", {8, 8, 0, 1, 0, 7, 0, 7, 0, 3, 0, 3, 6}, {0x48}, {0x48}, {0x48}},
        {"Color map", {8, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, {0x05}, {0x05}, {0x05}},
    };
    for (const Example& example : examples) {
        CAPTURE(example.name);
        const rfb::PixelFormat format = makeFormat(example.format);
        std::uint32_t pixel = 0x123456;
        format.convert({&pixel, 1});
        const auto bytes = [&](const rfb::PixelBytes& kind) {
            ByteWriter one, many;
            kind.put(one, pixel);
            kind.put(many, std::span<const std::uint32_t>(&pixel, 1));
            CHECK(std::ranges::equal(one.data(), many.data()));
            return std::vector<std::uint8_t>(one.data().begin(), one.data().end());
        };
        CHECK(bytes(format.full()) == example.full);
        CHECK(bytes(format.compact()) == example.compact);
        CHECK(bytes(format.tight()) == example.tight);
    }
}

TEST_CASE("Pixel formats that are not correct give an error") {
    const std::vector<std::uint8_t> correct = {32, 24, 0, 1, 0, 255, 0, 255, 0, 255, 16, 8, 0};
    const std::pair<std::size_t, std::uint8_t> changes[] = {
        {0, 24}, {0, 0}, {5, 254}, {5, 0}, {10, 25}, {10, 255}};
    for (const auto& [position, value] : changes) {
        auto values = correct;
        values[position] = value;
        CHECK_THROWS_AS(makeFormat(values), ProtocolError);
    }
    auto map = correct;
    map[3] = 0;
    CHECK_THROWS_AS(makeFormat(map), UnsupportedError);
}

TEST_CASE("DamageMap keeps all of the damage and has no overlap") {
    Random random(7);
    for (int round = 0; round < 200; ++round) {
        const Size size{1 + random.below(400), 1 + random.below(300)};
        rfb::DamageMap map;
        map.resize(size);
        CHECK(map.take() == std::vector<Rect>{{0, 0, size.width, size.height}});
        CHECK(map.empty());
        std::map<std::pair<int, int>, int> covered;
        std::vector<Rect> added;
        for (int i = random.below(12); i >= 0; --i) {
            added.push_back({random.below(420) - 10, random.below(320) - 10, random.below(150),
                             random.below(150)});
            map.add(added.back());
        }
        for (const Rect& area : map.take()) {
            REQUIRE(!area.empty());
            REQUIRE(area.fitsIn(size));
            for (int y = area.y; y < area.y + area.height; ++y) {
                for (int x = area.x; x < area.x + area.width; ++x) ++covered[{x, y}];
            }
        }
        bool complete = true;
        for (const Rect& area : added) {
            const Rect inside = area.intersect({0, 0, size.width, size.height});
            for (int y = inside.y; y < inside.y + inside.height; ++y) {
                for (int x = inside.x; x < inside.x + inside.width; ++x) {
                    complete = complete && covered[{x, y}] == 1;
                }
            }
        }
        CHECK(complete);
        CHECK(std::ranges::all_of(covered, [](const auto& item) { return item.second <= 1; }));
    }
}
