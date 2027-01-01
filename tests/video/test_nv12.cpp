// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <vector>

#include "nv12.h"
#include "screens.h"

using namespace solidvnc;
using namespace solidvnc::test;
using video::ColorMatrix;
using video::ColorRule;

namespace {

/** A picture in NV12 format with its memory. */
struct Picture {
    /**
     * Make a picture with some bytes after each row.
     * @param size  The size.
     */
    explicit Picture(Size size)
        : stride(size.width + 6), rows(size.height), data(static_cast<std::size_t>(stride * rows * 3 / 2), 0xEE) {}

    /** Get the two parts of the picture. */
    video::Nv12<std::uint8_t> parts() { return {data.data(), data.data() + stride * rows, stride}; }

    std::ptrdiff_t stride;
    std::ptrdiff_t rows;
    std::vector<std::uint8_t> data;
};

}  // namespace

TEST_CASE("The colors have the values of the two standards") {
    /** One color, and its values for BT.601 and BT.709 from 16 to 235. */
    struct Sample {
        Pixel color;
        int bt601[3], bt709[3];
    };
    constexpr Sample kSamples[] = {{0x000000, {16, 128, 128}, {16, 128, 128}},
                                   {0xFFFFFF, {235, 128, 128}, {235, 128, 128}},
                                   {0xFF0000, {81, 90, 240}, {63, 102, 240}},
                                   {0x00FF00, {145, 54, 34}, {173, 42, 26}},
                                   {0x0000FF, {41, 240, 110}, {32, 240, 118}}};
    constexpr Size kSize{4, 2};
    for (const Sample& sample : kSamples) {
        for (const ColorMatrix matrix : {ColorMatrix::Bt601, ColorMatrix::Bt709}) {
            CAPTURE(sample.color);
            const std::vector<Pixel> pixels(8, sample.color);
            Picture picture(kSize);
            video::toNv12(pixels.data(), 4, kSize, {matrix, false}, picture.parts());
            const int* const expected = matrix == ColorMatrix::Bt601 ? sample.bt601 : sample.bt709;
            CHECK(std::abs(picture.parts().luma[0] - expected[0]) <= 1);
            CHECK(std::abs(picture.parts().chroma[2] - expected[1]) <= 1);
            CHECK(std::abs(picture.parts().chroma[3] - expected[2]) <= 1);
            CHECK(picture.data[4] == 0xEE);  // The bytes after the row do not change.
        }
    }
}

TEST_CASE("A picture with smooth colors stays almost the same in NV12") {
    constexpr Size kSize{320, 200};
    const Framebuffer picture = gradientScreen(kSize);
    for (const ColorMatrix matrix : {ColorMatrix::Bt601, ColorMatrix::Bt709}) {
        for (const bool full : {false, true}) {
            const ColorRule rule{matrix, full};
            Picture middle(kSize);
            video::toNv12(picture.row(0), kSize.width, kSize, rule, middle.parts());
            std::vector<Pixel> result(static_cast<std::size_t>(kSize.area()));
            const auto parts = middle.parts();
            video::fromNv12({parts.luma, parts.chroma, parts.stride}, rule, result.data(), kSize.width, kSize);
            int largest = 0;
            for (std::size_t i = 0; i < result.size(); ++i) {
                for (int shift = 0; shift < 24; shift += 8) {
                    largest = std::max(largest, std::abs(static_cast<int>(result[i] >> shift & 255) -
                                                         static_cast<int>(picture.row(0)[i] >> shift & 255)));
                }
                CHECK_UNARY(result[i] >> 24 == 0);
            }
            CHECK(largest <= 6);
        }
    }
}
