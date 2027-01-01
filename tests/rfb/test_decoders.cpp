// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <vector>

#include "fake_server.h"
#include "differences.h"
#include "screens.h"
#include "solidvnc/base/error.h"
#include "solidvnc/rfb/encodings.h"
#include "zstd_codec.h"

using namespace solidvnc;
using namespace solidvnc::test;
namespace enc = solidvnc::rfb::encoding;

namespace {

/** Get pictures that use all of the tile types and filters. */
std::vector<Framebuffer> pictures() {
    std::vector<Framebuffer> list;
    Framebuffer solid;
    solid.resize({70, 33});
    solid.fill({0, 0, 70, 33}, 0x336699);
    list.push_back(solid);
    for (const int colors : {2, 3, 4, 5, 16, 17, 100}) {
        list.push_back(blockScreen({131, 97}, colors, static_cast<std::uint32_t>(colors)));
    }
    list.push_back(textScreen({640, 200}));
    list.push_back(photoScreen({150, 90}));
    list.push_back(gradientScreen({150, 90}));
    list.push_back(photoScreen({1, 1}));
    list.push_back(photoScreen({3, 1}));
    list.push_back(photoScreen({1, 200}));
    list.push_back(gradientScreen({20000, 2}));  // One row is larger than the read buffer.
    return list;
}

/**
 * Send a picture in some rectangles, and compare the result.
 * @param encoding  The encoding number.
 * @param picture   The picture.
 * @param filter    The filter for the Tight encoding.
 */
void checkPicture(std::int32_t encoding, const Framebuffer& picture,
                  TightFilter filter = TightFilter::Automatic) {
    const auto encoder = makeEncoder(encoding, filter);
    const Size size = picture.size();
    ServerScript server;
    server.handshake(size);
    // Two updates use the same zlib streams again.
    for (int round = 0; round < 2; ++round) {
        const int split = size.width / 3;
        server.update(split > 0 ? 2 : 1);
        if (split > 0) server.pixels(*encoder, picture, {0, 0, split, size.height});
        server.pixels(*encoder, picture, {split, 0, size.width - split, size.height});
    }
    EventLog log;
    const Played played = playScript(server.data(), log);
    CHECK_MESSAGE(played.result.reason == EndReason::ServerClosed, played.result.message);
    CHECK(log.updates == 2);
    CHECK(samePicture(log.last, picture));
}

/**
 * Send one rectangle of 16 x 16 pixels and get the end reason.
 * @param encoding  The encoding number.
 * @param data      The data of the rectangle.
 */
EndReason endReason(std::int32_t encoding, const ByteWriter& data) {
    ServerScript server;
    server.handshake({16, 16}).update(1).rectangle({0, 0, 16, 16}, encoding);
    // The additional data shows that the decoder stopped because of an
    // error, and not because of the end of the stream.
    server.bytes(data.data()).pad(4096);
    EventLog log;
    return playScript(server.data(), log).result.reason;
}

}  // namespace

TEST_CASE("Each decoder gives the picture that the encoder had") {
    for (const std::int32_t number : encoderNumbers()) {
        CAPTURE(number);
        for (const Framebuffer& picture : pictures()) {
            CAPTURE(picture.size().width);
            checkPicture(number, picture);
        }
    }
}

TEST_CASE("Tight filters give the correct picture") {
    for (const TightFilter filter : {TightFilter::Copy, TightFilter::Gradient}) {
        for (const Framebuffer& picture : pictures()) {
            checkPicture(enc::kTight, picture, filter);
        }
    }
}

TEST_CASE("CopyRect moves a part of the picture") {
    Framebuffer picture = blockScreen({60, 40}, 9, 4);
    const auto raw = makeEncoder(enc::kRaw);
    ServerScript server;
    server.handshake(picture.size()).update(2).pixels(*raw, picture, {0, 0, 60, 40});
    server.rectangle({5, 6, 30, 20}, enc::kCopyRect).u16(3).u16(4);
    EventLog log;
    playScript(server.data(), log);
    picture.copy({5, 6, 30, 20}, {3, 4});
    CHECK(samePicture(log.last, picture));
}

TEST_CASE("Decoders refuse data that is not correct") {
    using W = ByteWriter;
    CHECK(endReason(enc::kCopyRect, W().u16(1).u16(0)) == EndReason::ProtocolError);
    CHECK(endReason(enc::kRre, W().u32(1).u32(0).u32(0).u16(1).u16(0).u16(16).u16(1)) ==
          EndReason::ProtocolError);
    // Hextile: a part at x = 15 with a width of 2.
    CHECK(endReason(enc::kHextile, W().u8(8).u8(1).u8(0xF0).u8(0x10)) ==
          EndReason::ProtocolError);
    // Zlib: not a zlib header.
    CHECK(endReason(enc::kZlib, W().u32(4).u32(0xFFFFFFFF)) == EndReason::ProtocolError);
    CHECK(endReason(enc::kZlib, W().u32(0)) == EndReason::ProtocolError);
    CHECK(endReason(enc::kZstd, W().u32(4).u32(0xFFFFFFFF)) == EndReason::ProtocolError);
    CHECK(endReason(enc::kZstd, W().u32(0)) == EndReason::ProtocolError);
    // TRLE: an unknown type, a palette that is not there, a bad index, a long run.
    CHECK(endReason(enc::kTrle, W().u8(17)) == EndReason::ProtocolError);
    CHECK(endReason(enc::kTrle, W().u8(127)) == EndReason::ProtocolError);
    CHECK(endReason(enc::kTrle, W().u8(129).u8(0)) == EndReason::ProtocolError);
    CHECK(endReason(enc::kTrle, W().u8(3).pad(9).u8(0xFF)) == EndReason::ProtocolError);
    CHECK(endReason(enc::kTrle, W().u8(128).pad(3).u8(255).u8(1)) == EndReason::ProtocolError);
    // Tight: JPEG, which the client does not offer, and an unknown filter.
    CHECK(endReason(enc::kTight, W().u8(0x90)) == EndReason::ProtocolError);
    CHECK(endReason(enc::kTight, W().u8(0x40).u8(3)) == EndReason::ProtocolError);
}

TEST_CASE("The client refuses compressed data that is too long or too short") {
    Framebuffer picture = photoScreen({16, 16});
    for (const int height : {15, 17}) {
        // The data has a different number of rows than the rectangle.
        Framebuffer other = photoScreen({16, height});
        for (const std::int32_t number : {enc::kZlib, enc::kTight, enc::kZrle, enc::kZstd}) {
            CAPTURE(number);
            const auto encoder = makeEncoder(number, TightFilter::Copy);
            ByteWriter data;
            encoder->encode(other, {0, 0, 16, height}, data);
            CHECK(endReason(number, data) == EndReason::ProtocolError);
        }
    }
}

TEST_CASE("The client refuses a zstd window that is larger than its limit") {
    const std::vector<std::uint8_t> data(1000, 7);
    std::vector<std::uint8_t> result(data.size());
    ByteWriter compressed;
    rfb::ZstdWriter().compress(data, 3, 20, compressed);
    std::span<const std::uint8_t> input = compressed.data();
    CHECK(rfb::makeZstdExpander(20)->expand(input, result) == data.size());
    CHECK(result == data);
    CHECK(input.empty());
    input = compressed.data();
    CHECK_THROWS_AS(rfb::makeZstdExpander(19)->expand(input, result), ProtocolError);

    CHECK(rfb::windowLogFor(0) == 0);
    CHECK(rfb::windowLogFor((256 << 10) - 1) == 0);
    CHECK(rfb::windowLogFor(256 << 10) == 17);
    CHECK(rfb::windowLogFor(8 << 20) == 22);
    CHECK(rfb::windowLogFor(UINT64_MAX) == rfb::kMaxWindowLog);
}

TEST_CASE("The differences calculate each byte without the others") {
    for (std::uint32_t a = 0; a < 256; ++a) {
        for (std::uint32_t b = 0; b < 256; ++b) {
            // The bytes on the two sides show an overflow.
            const std::uint32_t x = 0xFF0000FF | a << 8 | b << 16;
            const std::uint32_t y = 0x01000001 | b << 8 | a << 16;
            const auto join = [](std::uint32_t side, std::uint32_t low, std::uint32_t high) {
                return side << 24 | (high & 255) << 16 | (low & 255) << 8 | side;
            };
            REQUIRE(rfb::averageBytes(x, y) == join(0x80, (a + b) / 2, (a + b) / 2));
            REQUIRE(rfb::addBytes(x, y) == join(0, a + b, a + b));
            REQUIRE(rfb::subtractBytes(x, y) == join(0xFE, a - b, b - a));
        }
    }
}
