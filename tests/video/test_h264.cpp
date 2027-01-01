// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "fake_codec.h"
#include "h264.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/**
 * Join parts of data.
 * @param parts  The parts.
 */
std::vector<std::uint8_t> join(std::initializer_list<std::vector<std::uint8_t>> parts) {
    std::vector<std::uint8_t> all;
    for (const auto& part : parts) all.insert(all.end(), part.begin(), part.end());
    return all;
}

}  // namespace

TEST_CASE("The size of a video is in its sequence unit") {
    for (const Size size : {Size{1920, 1080}, Size{640, 360}, Size{16, 16}, Size{4096, 2}, Size{1366, 768}}) {
        const std::vector<std::uint8_t> data = sequenceUnit(size);
        const auto list = video::units(data);
        REQUIRE(list.size() == 1);
        CHECK(list[0].type == video::UnitType::Sequence);
        const auto sequence = video::readSequence(list[0].data);
        REQUIRE(sequence);
        CHECK(sequence->size == size);
        CHECK(sequence->colors == video::usualColors(size));
        // Data that ends too early gives no size.
        for (std::size_t length = 0; length < 6; ++length) CHECK(!video::readSequence(list[0].data.first(length)));
    }
    // A high profile has more values. libx264 made this unit for 1280 x 720.
    const std::uint8_t high[] = {0x67, 0x64, 0x00, 0x1F, 0xAC, 0xD9, 0x40, 0x50, 0x05, 0xBB, 0x01, 0x10,
                                 0x00, 0x00, 0x03, 0x00, 0x10, 0x00, 0x00, 0x03, 0x03, 0xC0, 0xF1, 0x83, 0x19, 0x60};
    const auto sequence = video::readSequence(high);
    REQUIRE(sequence);
    CHECK(sequence->size == Size{1280, 720});
}

TEST_CASE("The data divides into frames") {
    const std::vector<std::uint8_t> sequence = sequenceUnit({64, 64});
    const std::vector<std::uint8_t> picture{0, 0, 0, 1, 0x68, 0xCE, 0x3C};
    const std::vector<std::uint8_t> key{0, 0, 1, 0x65, 0x88, 7, 7};
    const std::vector<std::uint8_t> keyRest{0, 0, 1, 0x65, 0x40, 8, 8};  // A different part of the same picture.
    const std::vector<std::uint8_t> next{0, 0, 0, 1, 0x41, 0x9A, 9};
    const std::vector<std::uint8_t> data = join({sequence, picture, key, keyRest, next, next});
    const auto list = video::frames(data);
    REQUIRE(list.size() == 3);
    CHECK(list[0].size() == sequence.size() + picture.size() + key.size() + keyRest.size());
    CHECK(list[1].size() == next.size());
    CHECK(list[2].size() == next.size());
    CHECK(video::frames({}).empty());
    CHECK(video::frames(sequence).empty());
    CHECK(video::frames(std::vector<std::uint8_t>{0, 0, 1}).empty());
}
