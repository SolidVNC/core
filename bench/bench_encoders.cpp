// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the server side with synthetic loads: the search for changes, and
// the time and the size of each encoding. Refer to docs/benchmarks.md.
//
//   bench_encoders [ROUNDS] [ENCODING] [BLOCK] [WINDOW]
//
//   ROUNDS    the number of measurements
//   ENCODING  a part of an encoding name, to measure only that encoding
//   BLOCK     the largest side of a rectangle, to compare block sizes
//   WINDOW    the zstd window, as a power of 2
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "encoder.h"
#include "loads.h"
#include "solidvnc/rfb/encodings.h"
#include "solidvnc/rfb/server_screen.h"

using namespace solidvnc;
using namespace solidvnc::test;
namespace enc = solidvnc::rfb::encoding;

namespace {

/** The result of one measurement. */
struct Result {
    double bytes = 0;
    double milliseconds = 0;
};

/**
 * Encode a load as a server session does.
 * @param load         The load.
 * @param encoding     The encoding number.
 * @param compression  The compression level and the zstd window.
 * @param side         The largest side of a rectangle.
 * @param rounds       The number of measurements.
 */
Result measure(const Load& load, std::int32_t encoding, rfb::Compression compression, int side,
               int rounds) {
    const rfb::PixelFormat format;
    std::vector<std::uint32_t> pixels;
    ByteWriter out;
    const double time = fastest(rounds, [&] {
        out.clear();
        // A new encoder has new compressed streams.
        const auto encoder = rfb::makeEncoder(encoding);
        const Size largest = encoder->maxBlock();
        const Size part{std::min(side, largest.width), std::min(side, largest.height)};
        for (const Update& update : load.updates) {
            split(update.area, part, [&](const Rect& block) {
                pixels.clear();
                for (int y = block.y; y < block.y + block.height; ++y) {
                    const Pixel* row = update.picture.row(y) + block.x;
                    pixels.insert(pixels.end(), row, row + block.width);
                }
                encoder->encode({pixels, block.width, block.height}, format, compression,
                                out);
            });
        }
    });
    const auto count = static_cast<double>(load.updates.size());
    return {static_cast<double>(out.size()) / count, time / count};
}

/**
 * Print the time that ServerScreen needs to find changes in the full screen.
 * @param rounds  The number of measurements.
 */
void measureScreen(int rounds) {
    const Rect all[] = {{0, 0, kScreen.width, kScreen.height}};
    const Framebuffer pictures[] = {textScreen(kScreen), photoScreen(kScreen)};
    rfb::ServerScreen screen(kScreen, "bench");
    screen.update(pictures[0], all);
    std::printf("%-38s %9.3f ms\n", "Compare the screen, no change",
                fastest(rounds, [&] { screen.update(pictures[0], all); }));
    int number = 0;
    std::printf("%-38s %9.3f ms\n", "Compare the screen, all pixels change",
                fastest(rounds, [&] { screen.update(pictures[++number % 2], all); }));
}

}  // namespace

/**
 * Start the program.
 * @param count   The number of arguments.
 * @param values  The arguments.
 */
int main(int count, char** values) {
    struct Item {
        const char* name;
        std::int32_t number;
        std::vector<int> levels;
    };
    const std::vector<int> levels{1, 2, 3, 4, 6, 9};
    const Item items[] = {{"raw", enc::kRaw, {0}},
                          {"hextile", enc::kHextile, {0}},
                          {"zrle", enc::kZrle, levels},
                          {"tight", enc::kTight, levels},
                          {"zstd", enc::kZstd, levels}};
    const int rounds = count > 1 ? std::max(1, std::atoi(values[1])) : 7;
    const std::string wanted = count > 2 ? values[2] : "";
    const int side = count > 3 ? std::max(1, std::atoi(values[3])) : 0xFFFF;
    const int window = count > 4 ? std::atoi(values[4]) : rfb::kDefaultWindowLog;

    if (wanted.empty()) measureScreen(rounds);
    std::printf("%-14s %-9s %5s %12s %12s\n", "load", "encoding", "level", "KB/update",
                "ms/update");
    for (const Load& load : makeLoads()) {
        for (const Item& item : items) {
            if (std::string(item.name).find(wanted) == std::string::npos) continue;
            for (const int level : item.levels) {
                const Result result = measure(load, item.number, {level, window}, side, rounds);
                std::printf("%-14s %-9s %5d %12.1f %12.3f\n", load.name, item.name, level,
                            result.bytes / 1000, result.milliseconds);
            }
        }
    }
    return 0;
}
