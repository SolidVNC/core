// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the time to decode a session of a Citrix server with synthetic
// loads. Refer to docs/benchmarks.md.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "color_script.h"
#include "ica_server.h"
#include "loads.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/ica/client_session.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/** The largest size that a server of this age usually has. */
constexpr Size kOldScreen{1024, 768};

/** One load: the drawing commands for a number of updates. */
struct Drawing {
    const char* name;
    int updates;
    ica::Bytes commands;
    bool color = false;  ///< Use the full-color format.
};

/**
 * Make the commands that start a screen.
 * @param color  Use the full-color format.
 */
ica::Bytes makeScreen(bool color) {
    return color ? ColorScript().screen(kOldScreen).data()
                 : DrawScript().screen(kOldScreen, 256).data();
}

/**
 * Make one line of a document that fills the width of the screen.
 * @param line  The number of the line.
 */
std::string makeLine(int line) {
    constexpr std::size_t kColumns = kOldScreen.width / 8;
    std::string text = "Line " + std::to_string(line) + ": ";
    while (text.size() < kColumns) text += "the text of a document. ";
    text.resize(kColumns);
    return text;
}

/**
 * Add the loads with 256 colors.
 * @param drawings  Receives the loads.
 */
void addPaletteDrawings(std::vector<Drawing>& drawings) {
    DrawScript text;
    for (int y = 0; y < kOldScreen.height; y += 16) text.text(makeLine(y / 16), {0, y}, 0, 9);
    drawings.push_back({"text page", 1, text.data()});

    DrawScript fills;
    Random random(5);
    for (int i = 0; i < 2000; ++i) {
        fills.fill({random.below(900), random.below(700), 4 + random.below(100), 2 + random.below(60)},
                   random.below(10));
    }
    drawings.push_back({"2000 areas", 1, fills.data()});

    // A document moves by one line: a copy of the screen, and one new line.
    DrawScript scroll;
    for (int i = 0; i < 50; ++i) {
        scroll.bytes({4}).pair(0, 0x800 | 16).area({0, 0, kOldScreen.width, kOldScreen.height - 16});
        scroll.text("The new line " + std::to_string(i), {0, kOldScreen.height - 16}, 0, 9);
    }
    drawings.push_back({"scrolling", 50, scroll.data()});

    ica::Raster photo(kOldScreen);
    for (int y = 0; y < kOldScreen.height; ++y) {
        for (int x = 0; x < kOldScreen.width; ++x) {
            photo.row(y)[x] = static_cast<std::uint8_t>((x * y >> 9) + random.below(8));
        }
    }
    drawings.push_back({"photo", 1, DrawScript().picture(photo, {0, 0}).data()});

    DrawScript lines;
    for (int i = 0; i < 1000; ++i) {
        lines.lines(0, random.below(16)).bytes({0x61});
        lines.point({random.below(1000), random.below(700)});
        lines.point({random.below(1000), random.below(700)});
    }
    drawings.push_back({"1000 lines", 1, lines.data()});
}

/**
 * Add the loads with full colors.
 * @param drawings  Receives the loads.
 */
void addColorDrawings(std::vector<Drawing>& drawings) {
    /** Add the commands of a script, without the start of the screen. */
    const auto add = [&](const char* name, int updates, const ColorScript& script) {
        const auto start = static_cast<std::ptrdiff_t>(makeScreen(true).size());
        drawings.push_back({name, updates, {script.data().begin() + start, script.data().end()}, true});
    };
    const Rect screen{0, 0, kOldScreen.width, kOldScreen.height};

    ColorScript text;
    text.screen(kOldScreen).fill(screen, 0xFFFFFF);
    for (int y = 0; y < kOldScreen.height; y += 16) text.text(makeLine(y / 16), {0, y}, 0x102030);
    add("text page", 1, text);

    ColorScript scroll;
    scroll.screen(kOldScreen);
    const Rect lastLine{0, kOldScreen.height - 16, kOldScreen.width, 16};
    for (int i = 0; i < 50; ++i) {
        scroll.bytes({0xA2, 0xCC}).area({0, 16, screen.width, lastLine.y}).at({0, 0});
        scroll.fill(lastLine, 0xFFFFFF).text(makeLine(i), {0, lastLine.y}, 0);
    }
    add("scrolling", 50, scroll);

    // The server divides large pictures. The usual height of a part is 64 pixels.
    constexpr Size kPart{256, 64};
    Random random(6);
    for (const auto& [name, noise] : {std::pair{"photo", 8}, std::pair{"gradient", 1}}) {
        const int spread = noise;
        ColorScript photo;
        photo.screen(kOldScreen);
        ica::ColorRaster part(kPart);
        for (int top = 0; top < kOldScreen.height; top += kPart.height) {
            for (int left = 0; left < kOldScreen.width; left += kPart.width) {
                for (int y = 0; y < kPart.height; ++y) {
                    for (int x = 0; x < kPart.width; ++x) {
                        const int value = (left + x) / 8 + (top + y) / 8;
                        const bool flat = x % 32 < 4;  // Short runs divide the noise.
                        const auto channel = [&] {
                            return static_cast<Pixel>(value + (flat ? 0 : random.below(spread)));
                        };
                        part.row(y)[x] = channel() << 16 | channel() << 8 | channel();
                    }
                }
                photo.picture(encodePicture(part, 24, ColorCodec::Changes), {left, top});
            }
        }
        add(name, 1, photo);
    }
}

/**
 * Decode a session.
 * @param data  The data of the server.
 */
void decode(const ica::Bytes& data) {
    SessionListener listener;
    ica::ClientOptions options;
    options.basicKey = kTestKey;
    ica::ClientSession session(std::make_unique<ReplayStream>(data), listener, options);
    const SessionResult result = session.run();
    if (result.reason == EndReason::ServerClosed) return;
    std::fprintf(stderr, "bench_ica: %s\n", result.message.c_str());
    std::exit(1);
}

}  // namespace

/**
 * Start the program.
 * @param count   The number of arguments.
 * @param values  The arguments: the number of measurements (optional).
 */
int main(int count, char** values) {
    const int rounds = count > 1 ? std::max(1, std::atoi(values[1])) : 15;
    std::printf("%-12s %-8s %-12s %12s %12s\n", "load", "colors", "protection", "KB/update", "ms/update");
    std::vector<Drawing> drawings;
    addPaletteDrawings(drawings);
    addColorDrawings(drawings);
    for (const Drawing& drawing : drawings) {
        for (const bool protect : {false, true}) {
            /** Make the data of a server that draws a number of times. */
            const auto makeServer = [&](bool draws) {
                IcaServer server({protect, protect});
                server.draw(makeScreen(drawing.color));
                if (draws) server.draw(drawing.commands);
                return server.data();
            };
            const ica::Bytes empty = makeServer(false);
            const ica::Bytes full = makeServer(true);
            // The start of a session is not a part of the result.
            const double start = fastest(rounds, [&] { decode(empty); });
            const double time = fastest(rounds, [&] { decode(full); }) - start;
            std::printf("%-12s %-8s %-12s %12.1f %12.3f\n", drawing.name,
                        drawing.color ? "24 bits" : "256", protect ? "full" : "none",
                        static_cast<double>(full.size() - empty.size()) / 1000 / drawing.updates,
                        time / drawing.updates);
        }
    }
    return 0;
}
