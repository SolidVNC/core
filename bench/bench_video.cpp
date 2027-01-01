// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Compares H.264 with the exact encodings for a synthetic video, and measures
// the search for the video area. Refer to docs/benchmarks.md.
#include <cmath>
#include <cstdio>

#include "encoder.h"
#include "h264.h"
#include "loads.h"
#include "rectangles.h"
#include "solidvnc/rfb/encodings.h"
#include "solidvnc/video/video_codec.h"
#include "video_finder.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

constexpr int kFrames = 60;

/**
 * Print a result.
 * @param name     The name of the method.
 * @param size     The size of the video.
 * @param bytes    The bytes of all frames.
 * @param encode   The milliseconds to encode all frames.
 * @param decode   The milliseconds to decode all frames.
 */
void print(const char* name, Size size, std::size_t bytes, double encode, double decode) {
    std::printf("%-6s %4d x %4d  %8.1f KB  %6.1f ms  %6.1f ms\n", name, size.width, size.height,
                static_cast<double>(bytes) / kFrames / 1024, encode / kFrames, decode / kFrames);
}

/**
 * Measure an exact encoding.
 * @param name    The name.
 * @param number  The encoding number.
 * @param size    The size of the video.
 * @param scene   A picture that is wider than the video. It moves to the left.
 */
void measureExact(const char* name, std::int32_t number, Size size, const Framebuffer& scene) {
    const auto encoder = rfb::makeEncoder(number);
    const rfb::PixelFormat format;
    std::vector<Pixel> pixels;
    ByteWriter out;
    std::size_t bytes = 0;
    const double time = fastest(1, [&] {
        for (int i = 0; i < kFrames; ++i) {
            out.clear();
            for (const Rect& block : rfb::cut({{0, 0, size.width, size.height}}, encoder->maxBlock())) {
                pixels.clear();
                for (int y = block.y; y < block.y + block.height; ++y) {
                    const Pixel* row = scene.row(y) + block.x + i * 4;
                    pixels.insert(pixels.end(), row, row + block.width);
                }
                encoder->encode({pixels, block.width, block.height}, format, {}, out);
            }
            bytes += out.size();
        }
    });
    print(name, size, bytes, time, 0);
}

/**
 * Measure the functions of the system.
 * @param size   The size of the video.
 * @param scene  A picture that is wider than the video. It moves to the left.
 */
void measureVideo(Size size, const Framebuffer& scene) {
    const video::VideoCodec* codec = video::systemCodec();
    const auto encoder =
        codec != nullptr ? codec->makeEncoder({size, 30, static_cast<int>(size.area() * 3)}) : nullptr;
    const auto decoder = codec != nullptr ? codec->makeDecoder(size) : nullptr;
    if (!encoder || !decoder) return static_cast<void>(std::puts("h264   This computer has no functions."));
    Framebuffer shown;
    shown.resize(size);
    std::vector<std::uint8_t> data;
    std::size_t bytes = 0;
    double encode = 0, decode = 0;
    for (int i = 0; i < kFrames; ++i) {
        data.clear();
        encode += fastest(1, [&] { encoder->encode(scene.row(0) + i * 4, scene.size().width, i == 0, data); });
        decode += fastest(1, [&] { decoder->decode(data, {shown.row(0), size.width, size}); });
        bytes += data.size();
    }
    print("h264", size, bytes, encode, decode);
}

/** Measure the search for the video area on a large screen. */
void measureFinder() {
    const Size size{3840, 2160};
    rfb::VideoFinder finder;
    finder.resize(size);
    const std::vector<Rect> cells = rfb::cut({{0, 0, size.width, size.height}}, {64, 64});
    auto now = rfb::VideoFinder::Clock::now();
    const double time = fastest(5, [&] {
        for (int i = 0; i < 300; ++i) {
            now += std::chrono::milliseconds(33);
            finder.add(cells, now, [](const Rect&) { return true; });
        }
    });
    std::printf("search 3840 x 2160  %.3f ms for each capture, video: %s\n", time / 300,
                finder.area(now) ? "yes" : "no");
}

}  // namespace

int main() {
    std::puts("method      size         size/frame    encode     decode");
    for (const Size size : {Size{640, 360}, Size{1280, 720}, Size{1920, 1080}}) {
        const Framebuffer scene = photoScreen({size.width + 4 * kFrames, size.height});
        measureExact("zstd", rfb::encoding::kZstd, size, scene);
        measureExact("zrle", rfb::encoding::kZrle, size, scene);
        measureVideo(size, scene);
    }
    measureFinder();
}
