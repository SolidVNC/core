// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "bitmap.h"
#include "rdp_server.h"
#include "screens.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/**
 * Decode a picture.
 * @param data        The data.
 * @param size        The size of the picture.
 * @param colorBits   The number of bits.
 * @param compressed  True if the data is compressed.
 */
Framebuffer decode(const rdp::Bytes& data, Size size, int colorBits, bool compressed = true) {
    rdp::BitmapDecoder decoder;
    const auto& pixels = decoder.decode({size, colorBits, compressed, data}, testPalette());
    Framebuffer picture;
    picture.resize(size);
    std::copy(pixels.begin(), pixels.end(), picture.row(0));
    return picture;
}

}  // namespace

TEST_CASE("The RDP bitmaps are exact with each number of color bits") {
    for (const Size size : {Size{1, 1}, Size{64, 64}, Size{5, 300}, Size{333, 40}}) {
        const Framebuffer pictures[] = {textScreen(size), photoScreen(size), gradientScreen(size),
                                        blockScreen(size, 2, 7), blockScreen(size, 1, 3)};
        for (const Framebuffer& picture : pictures) {
            for (const int bits : kRdpColorBits) {
                for (const bool compress : {false, true}) {
                    CAPTURE(size.width);
                    CAPTURE(bits);
                    CAPTURE(compress);
                    const Framebuffer expected = reduceColors(picture, bits);
                    const auto data =
                        encodeBitmap(expected, {0, 0, size.width, size.height}, bits, compress);
                    CHECK(samePicture(decode(data, size, bits, compress), expected));
                }
            }
        }
    }
}

TEST_CASE("The special run length commands of RDP have their fixed meaning") {
    // White, black, two fixed masks, and two background commands in the first
    // row. The second one starts with a pixel in the foreground color.
    const rdp::Bytes data{0xFD, 0xFE, 0xF9, 0xFA, 0x02, 0x04};
    const Framebuffer picture = decode(data, {24, 1}, 16);
    constexpr Pixel W = 0xFFFFFF;
    const Pixel expected[] = {W, 0, W, W, 0, 0, 0, 0, 0, 0, W, 0, W, 0, 0, 0, 0, 0, 0, 0, W, 0, 0, 0};
    CHECK(std::equal(std::begin(expected), std::end(expected), picture.row(0)));
}

TEST_CASE("Two background commands at the start of a row have no foreground pixel") {
    // The first command ends the first row, which is a special position.
    const Framebuffer picture = decode({0x04, 0x04}, {4, 2}, 16);
    CHECK(std::all_of(picture.row(0), picture.row(2), [](Pixel p) { return p == 0; }));
}

TEST_CASE("An incorrect RDP bitmap is an error") {
    const Size size{8, 2};
    CHECK_THROWS_AS(decode({}, size, 16), ProtocolError);
    CHECK_THROWS_AS(decode({0x08}, size, 16), ProtocolError);               // Too few pixels.
    CHECK_THROWS_AS(decode({0xF0, 0xFF, 0xFF}, size, 16), ProtocolError);   // Too many pixels.
    CHECK_THROWS_AS(decode({0x90, 1}, size, 16), ProtocolError);            // No color numbers.
    CHECK_THROWS_AS(decode({0xA1}, size, 16), ProtocolError);               // No such command.
    CHECK_THROWS_AS(decode({0x31}, size, 32), ProtocolError);               // Less colors.
    CHECK_THROWS_AS(decode({0x30, 0x00}, size, 32), ProtocolError);         // An empty part.
    CHECK_THROWS_AS(decode({0x30, 0x09}, size, 32), ProtocolError);         // A long run.
    CHECK_THROWS_AS(decode({1, 2, 3}, size, 24, false), ProtocolError);
    CHECK_THROWS_AS(decode({1, 2, 3}, size, 7, false), ProtocolError);
    CHECK_THROWS_AS(decode({0x04}, size, 255), ProtocolError);
}
