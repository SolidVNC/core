// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
// Our decoder must give the same result as FreeRDP, which is an independent
// implementation of the same specification. The encoders of FreeRDP do not keep
// all of the colors, thus the test compares the decoders and not the pictures.
#include <doctest/doctest.h>
#include <freerdp/codec/interleaved.h>
#include <freerdp/codec/planar.h>

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <vector>

#include "bitmap.h"
#include "rdp_server.h"
#include "screens.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

constexpr Size kSize{64, 64};

constexpr UINT32 kStride = 64 * 4;

using PlanarContext =
    std::unique_ptr<BITMAP_PLANAR_CONTEXT, decltype(&freerdp_bitmap_planar_context_free)>;
using RunLengthContext =
    std::unique_ptr<BITMAP_INTERLEAVED_CONTEXT, decltype(&bitmap_interleaved_context_free)>;

/** Make the FreeRDP object for the planar method. */
PlanarContext planarContext() {
    return {freerdp_bitmap_planar_context_new(PLANAR_FORMAT_HEADER_NA | PLANAR_FORMAT_HEADER_RLE,
                                              64, 64),
            freerdp_bitmap_planar_context_free};
}

/**
 * Make the FreeRDP object for the run lengths.
 * @param compress  True for an encoder.
 */
RunLengthContext runLengthContext(bool compress) {
    return {bitmap_interleaved_context_new(compress), bitmap_interleaved_context_free};
}

/**
 * Compress a picture with FreeRDP.
 * @param picture    The picture.
 * @param colorBits  The number of bits.
 */
rdp::Bytes compress(const Framebuffer& picture, int colorBits) {
    const auto* const source = reinterpret_cast<const BYTE*>(picture.row(0));
    if (colorBits == 32) {
        UINT32 size = 0;
        const std::unique_ptr<BYTE, decltype(&std::free)> data(
            freerdp_bitmap_compress_planar(planarContext().get(), source, PIXEL_FORMAT_BGRX32, 64,
                                           64, kStride, nullptr, &size),
            std::free);
        REQUIRE(data);
        return {data.get(), data.get() + size};
    }
    rdp::Bytes data(64 * kStride);
    auto size = static_cast<UINT32>(data.size());
    REQUIRE(interleaved_compress(runLengthContext(true).get(), data.data(), &size, 64, 64, source,
                                 PIXEL_FORMAT_BGRX32, kStride, 0, 0, nullptr,
                                 static_cast<UINT32>(colorBits)));
    data.resize(size);
    return data;
}

/**
 * Examine that the two decoders give the same picture.
 * @param data       The compressed bitmap.
 * @param colorBits  The number of bits.
 */
bool decodersAgree(const rdp::Bytes& data, int colorBits) {
    // FreeRDP rounds the color when it changes 16 bits to 32 bits, thus keep the 16 bits.
    std::vector<std::uint16_t> numbers(64 * 64);
    std::vector<Pixel> theirs(64 * 64);
    const bool small = colorBits < 24;
    auto* const to = small ? reinterpret_cast<BYTE*>(numbers.data())
                           : reinterpret_cast<BYTE*>(theirs.data());
    const auto size = static_cast<UINT32>(data.size());
    if (colorBits == 32) {
        REQUIRE(freerdp_bitmap_decompress_planar(planarContext().get(), data.data(), size, 64, 64,
                                                 to, PIXEL_FORMAT_BGRX32, kStride, 0, 0, 64, 64,
                                                 TRUE));
    } else {
        REQUIRE(interleaved_decompress(runLengthContext(false).get(), data.data(), size, 64, 64,
                                       static_cast<UINT32>(colorBits), to,
                                       colorBits == 15   ? PIXEL_FORMAT_RGB15
                                       : colorBits == 16 ? PIXEL_FORMAT_RGB16
                                                         : PIXEL_FORMAT_BGRX32,
                                       small ? kStride / 2 : kStride, 0, 0, 64, 64, nullptr));
    }
    for (std::size_t i = 0; small && i < numbers.size(); ++i) {
        theirs[i] = rdp::toPixel(numbers[i], colorBits, testPalette());
    }
    rdp::BitmapDecoder decoder;
    const auto& ours = decoder.decode({kSize, colorBits, true, data}, testPalette());
    return std::equal(ours.begin(), ours.end(), theirs.begin(),
                      [](Pixel a, Pixel b) { return ((a ^ b) & 0xFFFFFF) == 0; });
}

}  // namespace

TEST_CASE("Our decoder gives the same picture as FreeRDP") {
    const Framebuffer pictures[] = {textScreen(kSize), photoScreen(kSize), gradientScreen(kSize),
                                    blockScreen(kSize, 3, 5)};
    for (const Framebuffer& picture : pictures) {
        for (const int bits : {15, 16, 24, 32}) {
            CAPTURE(bits);
            CHECK(decodersAgree(compress(picture, bits), bits));
            CHECK(decodersAgree(encodeBitmap(picture, {0, 0, 64, 64}, bits), bits));
        }
    }
}
