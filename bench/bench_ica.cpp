// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the time to decode a session of a Citrix server with synthetic
// loads. Refer to docs/benchmarks.md.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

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
    DrawScript script;
};

/**
 * Draw a screen of text.
 * @param script  Receives the commands.
 * @param first   The number of the first line.
 */
void drawPage(DrawScript& script, int first) {
    constexpr int kColumns = kOldScreen.width / 8;
    for (int line = 0; line < kOldScreen.height / 16; ++line) {
        std::string text = "Line " + std::to_string(first + line) + ": ";
        while (static_cast<int>(text.size()) < kColumns) text += "the text of a document. ";
        text.resize(static_cast<std::size_t>(kColumns));
        script.text(text, {0, line * 16}, 0, 9);
    }
}

/** Make the loads. */
std::vector<Drawing> makeDrawings() {
    std::vector<Drawing> drawings;
    DrawScript text;
    drawPage(text, 0);
    drawings.push_back({"text page", 1, text});

    DrawScript fills;
    Random random(5);
    for (int i = 0; i < 2000; ++i) {
        fills.fill({random.below(900), random.below(700), 4 + random.below(100), 2 + random.below(60)},
                   random.below(10));
    }
    drawings.push_back({"2000 areas", 1, fills});

    // A document moves by one line: a copy of the screen, and one new line.
    DrawScript scroll;
    for (int i = 0; i < 50; ++i) {
        scroll.bytes({4}).pair(0, 0x800 | 16).area({0, 0, kOldScreen.width, kOldScreen.height - 16});
        scroll.text("The new line " + std::to_string(i), {0, kOldScreen.height - 16}, 0, 9);
    }
    drawings.push_back({"scrolling", 50, scroll});

    ica::Raster photo(kOldScreen);
    for (int y = 0; y < kOldScreen.height; ++y) {
        for (int x = 0; x < kOldScreen.width; ++x) {
            photo.row(y)[x] = static_cast<std::uint8_t>((x * y >> 9) + random.below(8));
        }
    }
    drawings.push_back({"photo", 1, DrawScript().picture(photo, {0, 0})});

    DrawScript lines;
    for (int i = 0; i < 1000; ++i) {
        lines.lines(0, random.below(16)).bytes({0x61});
        lines.point({random.below(1000), random.below(700)});
        lines.point({random.below(1000), random.below(700)});
    }
    drawings.push_back({"1000 lines", 1, lines});
    return drawings;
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
    std::printf("%-12s %-12s %12s %12s\n", "load", "protection", "KB/update", "ms/update");
    for (const Drawing& drawing : makeDrawings()) {
        for (const bool protect : {false, true}) {
            /** Make the data of a server that draws a number of times. */
            const auto makeServer = [&](bool draws) {
                IcaServer server({protect, protect});
                server.draw(DrawScript().screen(kOldScreen, 256));
                if (draws) server.draw(drawing.script);
                return server.data();
            };
            const ica::Bytes empty = makeServer(false);
            const ica::Bytes full = makeServer(true);
            // The start of a session is not a part of the result.
            const double start = fastest(rounds, [&] { decode(empty); });
            const double time = fastest(rounds, [&] { decode(full); }) - start;
            std::printf("%-12s %-12s %12.1f %12.3f\n", drawing.name, protect ? "full" : "none",
                        static_cast<double>(full.size() - empty.size()) / 1000 / drawing.updates,
                        time / drawing.updates);
        }
    }
    return 0;
}
