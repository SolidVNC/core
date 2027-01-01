// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
// Our decoders for the graphics pipeline must give the same result as FreeRDP,
// which is an independent implementation of the same specifications.
#include <doctest/doctest.h>
#include <freerdp/codec/clear.h>
#include <freerdp/codec/planar.h>
#include <freerdp/codec/progressive.h>
#include <freerdp/codec/region.h>
#include <freerdp/codec/rfx.h>
#include <freerdp/codec/zgfx.h>
#include <freerdp/settings.h>

#include <cstdlib>
#include <memory>
#include <vector>

#include "bulk.h"
#include "clear_codec.h"
#include "graphics/bulk.h"
#include "graphics/clear_codec.h"
#include "graphics/planar.h"
#include "graphics/progressive.h"
#include "graphics/remote_fx.h"
#include "remote_fx.h"
#include "screens.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/** The two sizes have complete tiles, and parts of tiles. */
constexpr Size kSizes[] = {{128, 64}, {150, 70}};

/** FreeRDP uses a faster calculation for the colors, which is not as exact. */
constexpr int kTolerance = 2;

/** The thread sanitizer does not know the threads of the FreeRDP library. */
constexpr UINT32 kOneThread = THREADING_FLAGS_DISABLE_THREADS;

/** A list of areas of FreeRDP. */
struct Region {
    Region() { region16_init(&value); }
    ~Region() { region16_uninit(&value); }
    Region(const Region&) = delete;
    Region& operator=(const Region&) = delete;

    REGION16 value{};
};

/**
 * Get the largest difference between two pictures, in one color of a pixel.
 * @param a  A picture.
 * @param b  A picture with the same size.
 */
int difference(const Framebuffer& a, const Framebuffer& b) {
    int largest = 0;
    for (int y = 0; y < a.size().height; ++y) {
        for (int x = 0; x < a.size().width; ++x) {
            for (int shift = 0; shift < 24; shift += 8) {
                const int one = static_cast<int>(a.row(y)[x] >> shift & 0xFF);
                const int two = static_cast<int>(b.row(y)[x] >> shift & 0xFF);
                largest = std::max(largest, std::abs(one - two));
            }
        }
    }
    return largest;
}

/** Get the pixels of a picture as the bytes that FreeRDP uses. */
BYTE* bytesOf(Framebuffer& picture) { return reinterpret_cast<BYTE*>(picture.row(0)); }

/** Decodes progressive RemoteFX with our decoder and with FreeRDP. */
class ProgressivePair {
public:
    /**
     * Prepare the decoders.
     * @param size  The size of the surface.
     */
    explicit ProgressivePair(Size size) {
        ours.resize(size);
        theirs.resize(size);
        REQUIRE(progressive_create_surface_context(context_.get(), 1, static_cast<UINT32>(size.width),
                                                   static_cast<UINT32>(size.height)) >= 0);
    }

    /**
     * Decode data.
     * @param data  The data.
     */
    void draw(const rdp::Bytes& data) {
        const Size size = ours.size();
        std::vector<Rect> damage;
        decoder_.draw(data, {0, 0, size.width, size.height}, ours, damage);
        Region region;
        REQUIRE(progressive_decompress(context_.get(), data.data(), static_cast<UINT32>(data.size()),
                                       bytesOf(theirs), PIXEL_FORMAT_BGRX32,
                                       static_cast<UINT32>(size.width) * 4, 0, 0, &region.value, 1,
                                       ++frame_) >= 0);
    }

    Framebuffer ours;
    Framebuffer theirs;

private:
    rdp::ProgressiveDecoder decoder_;
    std::unique_ptr<PROGRESSIVE_CONTEXT, decltype(&progressive_context_free)> context_{
        progressive_context_new_ex(FALSE, kOneThread), progressive_context_free};
    UINT32 frame_ = 0;
};

/**
 * Get some different pictures.
 * @param size  The size.
 */
std::vector<Framebuffer> pictures(Size size) {
    return {photoScreen(size), textScreen(size), gradientScreen(size), blockScreen(size, 3, 5)};
}

}  // namespace

TEST_CASE("Progressive RemoteFX gives the same picture as FreeRDP") {
    for (const Size size : kSizes) {
        for (const auto layout : {rdp::BandLayout::Usual, rdp::BandLayout::Extended}) {
            ProgressivePair pair(size);
            for (const Framebuffer& picture : pictures(size)) {
                CAPTURE(size.width);
                CAPTURE(static_cast<int>(layout));
                ProgressiveEncoder encoder(layout);
                pair.draw(encoder.start(picture));
                CHECK(difference(pair.ours, pair.theirs) <= kTolerance);
                // The encoder removes the smallest details, thus this is not exact.
                CHECK(difference(pair.ours, picture) <= 40);
                pair.draw(encoder.start(picture, 5));
                CHECK(difference(pair.ours, pair.theirs) <= kTolerance);
                for (const int missing : {3, 2, 0}) {
                    CAPTURE(missing);
                    pair.draw(encoder.upgrade(missing));
                    // FreeRDP always uses the positions of the extended layout here.
                    if (layout == rdp::BandLayout::Extended) {
                        CHECK(difference(pair.ours, pair.theirs) <= kTolerance);
                    }
                }
                CHECK(difference(pair.ours, picture) <= 40);
                pair.draw(encoder.change(textScreen(size)));
                if (layout == rdp::BandLayout::Extended) {
                    CHECK(difference(pair.ours, pair.theirs) <= kTolerance);
                }
                CHECK(difference(pair.ours, textScreen(size)) <= 40);
            }
        }
    }
}

TEST_CASE("RemoteFX gives the same picture as FreeRDP") {
    for (const Size size : kSizes) {
        for (const auto mode : {rdp::RunLengthMode::One, rdp::RunLengthMode::Three}) {
            for (const Framebuffer& picture : pictures(size)) {
                CAPTURE(size.width);
                CAPTURE(static_cast<int>(mode));
                const rdp::Bytes data = encodeRemoteFx(picture, mode);
                Framebuffer ours, theirs;
                ours.resize(size);
                theirs.resize(size);
                std::vector<Rect> damage;
                rdp::RemoteFxDecoder().draw(data, {0, 0, size.width, size.height}, ours, damage);
                const std::unique_ptr<RFX_CONTEXT, decltype(&rfx_context_free)> context(
                    rfx_context_new_ex(FALSE, kOneThread), rfx_context_free);
                REQUIRE(rfx_context_reset(context.get(), static_cast<UINT32>(size.width),
                                          static_cast<UINT32>(size.height)));
                Region region;
                REQUIRE(rfx_process_message(context.get(), data.data(),
                                            static_cast<UINT32>(data.size()), 0, 0, bytesOf(theirs),
                                            PIXEL_FORMAT_BGRX32, static_cast<UINT32>(size.width) * 4,
                                            static_cast<UINT32>(size.height), &region.value));
                CHECK(difference(ours, theirs) <= kTolerance);
                CHECK(difference(ours, picture) <= 40);
            }
        }
    }
}

TEST_CASE("ClearCodec gives the same picture as FreeRDP") {
    for (const Size size : kSizes) {
        ClearEncoder encoder;
        rdp::ClearCodecDecoder decoder;
        const std::unique_ptr<CLEAR_CONTEXT, decltype(&clear_context_free)> context(
            clear_context_new(FALSE), clear_context_free);
        for (const auto method : {ClearMethod::Runs, ClearMethod::Columns, ClearMethod::Plain,
                                  ClearMethod::NsCodec, ClearMethod::Palette}) {
            for (const Framebuffer& picture : pictures(size)) {
                CAPTURE(size.width);
                CAPTURE(static_cast<int>(method));
                if (method == ClearMethod::Palette && difference(picture, textScreen(size)) != 0) {
                    continue;  // The other pictures have too many colors.
                }
                const rdp::Bytes data = encoder.encode(picture, method);
                Framebuffer ours, theirs;
                ours.resize(size);
                theirs.resize(size);
                std::vector<Rect> damage;
                decoder.draw(data, {0, 0, size.width, size.height}, ours, damage);
                const auto width = static_cast<UINT32>(size.width);
                const auto height = static_cast<UINT32>(size.height);
                REQUIRE(clear_decompress(context.get(), data.data(), static_cast<UINT32>(data.size()),
                                         width, height, bytesOf(theirs), PIXEL_FORMAT_BGRX32,
                                         width * 4, 0, 0, width, height, nullptr) >= 0);
                CHECK(difference(ours, theirs) == 0);
                if (method != ClearMethod::NsCodec) CHECK(difference(ours, picture) == 0);
            }
        }
    }
}

TEST_CASE("The planar method with color differences gives the same picture as FreeRDP") {
    constexpr Size kSize{64, 48};
    const std::unique_ptr<BITMAP_PLANAR_CONTEXT, decltype(&freerdp_bitmap_planar_context_free)>
        context(freerdp_bitmap_planar_context_new(0, 64, 64), freerdp_bitmap_planar_context_free);
    for (const Framebuffer& picture : pictures(kSize)) {
        for (const int lostBits : {1, 3}) {
            for (const bool halved : {false, true}) {
                CAPTURE(lostBits);
                CAPTURE(halved);
                const rdp::Bytes data = encodePlanar(picture, lostBits, halved);
                std::vector<Pixel> pixels;
                rdp::PlanarDecoder().decode(data, kSize, pixels);
                Framebuffer ours, theirs;
                ours.resize(kSize);
                theirs.resize(kSize);
                std::copy(pixels.begin(), pixels.end(), ours.row(0));
                REQUIRE(freerdp_bitmap_decompress_planar(
                    context.get(), data.data(), static_cast<UINT32>(data.size()), kSize.width,
                    kSize.height, bytesOf(theirs), PIXEL_FORMAT_BGRX32, kSize.width * 4, 0, 0,
                    kSize.width, kSize.height, FALSE));
                CHECK(difference(ours, theirs) == 0);
            }
        }
    }
}

TEST_CASE("The RDP 8 compression gives the same data as FreeRDP") {
    BulkEncoder encoder;
    rdp::BulkDecoder decoder;
    const std::unique_ptr<ZGFX_CONTEXT, decltype(&zgfx_context_free)> context(
        zgfx_context_new(FALSE), zgfx_context_free);
    // All of the pictures are larger than the history.
    for (int i = 0; i < 30; ++i) {
        CAPTURE(i);
        const Size size{200, 50 + 10 * i};
        const Framebuffer picture = i % 3 ? textScreen(size, i) : photoScreen(size, 3);
        const auto* const bytes = reinterpret_cast<const std::uint8_t*>(picture.row(0));
        const rdp::ByteView message(bytes, static_cast<std::size_t>(size.area()) * 4);
        const rdp::Bytes data = encoder.encode(message, i % 2 ? 65535 : 20000);
        const rdp::ByteView ours = decoder.decode(data);
        CHECK(std::equal(ours.begin(), ours.end(), message.begin(), message.end()));
        CHECK(data.size() < message.size());
        BYTE* theirs = nullptr;
        UINT32 count = 0;
        REQUIRE(zgfx_decompress(context.get(), data.data(), static_cast<UINT32>(data.size()),
                                &theirs, &count, 0) >= 0);
        CHECK(std::equal(ours.begin(), ours.end(), theirs, theirs + count));
        free(theirs);
    }
}
