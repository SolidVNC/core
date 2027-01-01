// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <random>
#include <string>

#include "h264.h"
#include "screens.h"
#include "solidvnc/video/video_codec.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/**
 * Get the mean of the squares of the differences.
 * @param a  The first picture.
 * @param b  The second picture.
 * @param x  The column of b for the first column of a.
 */
double difference(const Framebuffer& a, const Framebuffer& b, int x) {
    double sum = 0;
    for (int row = 0; row < a.size().height; ++row) {
        for (int column = 0; column < a.size().width; ++column) {
            for (int shift = 0; shift < 24; shift += 8) {
                const int one = static_cast<int>(a.row(row)[column] >> shift & 255) -
                                static_cast<int>(b.row(row)[column + x] >> shift & 255);
                sum += one * one;
            }
        }
    }
    return sum / static_cast<double>(a.size().area() * 3);
}

/**
 * Tell if this computer must have a function.
 * @param name  The name of the variable of the environment.
 */
bool isNeeded(const char* name) {
    const char* const value = std::getenv(name);
    return value != nullptr && *value != '\0';
}

}  // namespace

// Set SOLIDVNC_NEEDS_VIDEO on a computer that must have the functions.
TEST_CASE("The system encodes and decodes video") {
    const video::VideoCodec* codec = video::systemCodec();
    const Size size{640, 360};
    auto encoder = codec != nullptr ? codec->makeEncoder({size, 30, 2'000'000}) : nullptr;
    auto decoder = codec != nullptr && codec->canDecode() ? codec->makeDecoder(size) : nullptr;
    if (!encoder || !decoder) {
        MESSAGE("This computer cannot do this. Encoder: " << (encoder != nullptr) << ", decoder: " << (decoder != nullptr));
        CHECK(!isNeeded("SOLIDVNC_NEEDS_VIDEO"));
        return;
    }
    const Framebuffer wide = gradientScreen({size.width + 64, size.height});
    Framebuffer shown;
    shown.resize({size.width + 10, size.height});
    std::vector<std::uint8_t> data;
    for (int i = 0; i < 12; ++i) {
        CAPTURE(i);
        const bool key = i == 0 || i == 8;
        data.clear();
        REQUIRE(encoder->encode(wide.row(0) + i * 4, wide.size().width, key, data));
        REQUIRE(video::frames(data).size() == 1);
        const auto units = video::units(data);
        const auto sequence = std::ranges::find(units, video::UnitType::Sequence, &video::Unit::type);
        CHECK((sequence != units.end()) == key);
        if (sequence != units.end()) CHECK(video::readSequence(sequence->data)->size == size);
        REQUIRE(decoder->decode(data, {shown.row(0), shown.size().width, size}));
        Framebuffer part;
        part.resize(size);
        for (int y = 0; y < size.height; ++y) std::copy_n(shown.row(y), size.width, part.row(y));
        // The value 40 is a good quality (32 dB).
        CHECK(difference(part, wide, i * 4) < 40);
        CHECK(shown.row(0)[size.width] == 0);
    }
}

TEST_CASE("The bit rate can change while the video plays") {
    const video::VideoCodec* codec = video::systemCodec();
    const Size size{640, 360};
    const auto encoder = codec != nullptr ? codec->makeEncoder({size, 30, 4'000'000}) : nullptr;
    if (!encoder) return;
    std::mt19937 random(1);
    Framebuffer picture = gradientScreen(size);
    /** Encode one second with new noise in each frame and get the size of its second half. */
    const auto play = [&] {
        std::size_t bytes = 0;
        for (int i = 0; i < 30; ++i) {
            for (int y = 0; y < size.height; ++y) {
                for (int x = 0; x < size.width; ++x) picture.row(y)[x] ^= random() & 0x1F1F1F;
            }
            std::vector<std::uint8_t> data;
            REQUIRE(encoder->encode(picture.row(0), size.width, false, data));
            if (i >= 15) bytes += data.size();
        }
        return bytes;
    };
    const std::size_t fast = play();
    encoder->setBitRate(1'000'000);
    const std::size_t slow = play();
    encoder->setBitRate(4'000'000);
    const std::size_t fastAgain = play();
    MESSAGE("Bytes: " << fast << ", " << slow << ", " << fastAgain);
    CHECK(slow < fast * 2 / 3);
    CHECK(slow < fastAgain * 2 / 3);
}

// The data is from openh264. Each system must show the same colors. Android has
// only a decoder, thus SOLIDVNC_NEEDS_DECODER is for this test.
TEST_CASE("The system decodes the video of a different computer") {
    constexpr Size kSize{320, 180};
    const char* const other = std::getenv("SOLIDVNC_TEST_DATA");
    std::ifstream file(std::string(other != nullptr ? other : TEST_DATA_DIR) + "/gradient.h264", std::ios::binary);
    const std::vector<char> text{std::istreambuf_iterator<char>(file), {}};
    const std::vector<std::uint8_t> data(text.begin(), text.end());
    const auto frames = video::frames(data);
    REQUIRE(frames.size() == 12);

    const video::VideoCodec* codec = video::systemCodec();
    const auto decoder = codec != nullptr && codec->canDecode() ? codec->makeDecoder(kSize) : nullptr;
    if (!decoder) {
        CHECK(!isNeeded("SOLIDVNC_NEEDS_VIDEO"));
        CHECK(!isNeeded("SOLIDVNC_NEEDS_DECODER"));
        return;
    }
    const Framebuffer wide = gradientScreen({kSize.width + 64, kSize.height});
    Framebuffer shown;
    shown.resize(kSize);
    for (int i = 0; i < 12; ++i) {
        CAPTURE(i);
        REQUIRE(decoder->decode(frames[static_cast<std::size_t>(i)], {shown.row(0), kSize.width, kSize}));
        CHECK(difference(shown, wide, i * 4) < 40);
    }
}
