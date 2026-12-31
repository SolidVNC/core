// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the time and the size of each encoding with synthetic loads.
// Refer to docs/benchmarks.md.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "decoder.h"
#include "encoders.h"
#include "screens.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/rfb/encodings.h"

using namespace solidvnc;
using namespace solidvnc::test;
namespace enc = solidvnc::rfb::encoding;

namespace {

constexpr Size kScreen{1920, 1080};

/** One update: a picture and the area that changed. */
struct Update {
    Framebuffer picture;
    Rect area;
};

/** A synthetic load. */
struct Load {
    const char* name;
    std::vector<Update> updates;
};

/** Make the loads. */
std::vector<Load> makeLoads() {
    const Rect full{0, 0, kScreen.width, kScreen.height};
    std::vector<Load> loads;
    loads.push_back({"open window", {{textScreen(kScreen), full}}});

    Load typing{"typing", {}};
    const Framebuffer page = textScreen(kScreen);
    // Each key press changes an area of about one word.
    for (int i = 0; i < 100; ++i) {
        typing.updates.push_back({page, {400 + i % 50 * 8, 180 + i / 50 * 18, 60, 18}});
    }
    loads.push_back(std::move(typing));

    Load scroll{"scrolling", {}};
    for (int i = 0; i < 5; ++i) scroll.updates.push_back({textScreen(kScreen, 3 * i), full});
    loads.push_back(std::move(scroll));

    loads.push_back({"photo", {{photoScreen(kScreen), full}}});
    return loads;
}

/**
 * Divide an area into parts, as a server does.
 * @param area    The area.
 * @param action  The function. Its parameter is the part.
 */
void split(const Rect& area, const std::function<void(const Rect&)>& action) {
    constexpr int kWidth = 480;
    constexpr int kHeight = 135;
    for (int y = 0; y < area.height; y += kHeight) {
        for (int x = 0; x < area.width; x += kWidth) {
            action({area.x + x, area.y + y, std::min(kWidth, area.width - x),
                    std::min(kHeight, area.height - y)});
        }
    }
}

/** The result of one measurement. */
struct Result {
    std::size_t bytes = 0;
    double milliseconds = 0;
};

/**
 * Encode a load one time, then measure the time to decode it.
 * @param load    The load.
 * @param number  The encoding number.
 * @param filter  The filter for Tight.
 * @param rounds  The number of measurements. The result is the median.
 */
Result measure(const Load& load, std::int32_t number, TightFilter filter, int rounds) {
    const auto encoder = makeEncoder(number, filter);
    ByteWriter data;
    for (const Update& update : load.updates) {
        split(update.area, [&](const Rect& part) { encoder->encode(update.picture, part, data); });
    }
    std::vector<double> times;
    Framebuffer picture;
    picture.resize(kScreen);
    for (int round = 0; round < rounds; ++round) {
        // A new decoder has new zlib streams.
        auto decoders = rfb::makeDecoders();
        const auto decoder = std::find_if(decoders.begin(), decoders.end(), [&](const auto& item) {
            return item->encoding() == number;
        });
        ReplayStream stream({data.data().begin(), data.data().end()});
        ByteReader reader(stream);
        const auto start = std::chrono::steady_clock::now();
        for (const Update& update : load.updates) {
            split(update.area, [&](const Rect& part) { (*decoder)->decode(reader, part, picture); });
        }
        const std::chrono::duration<double, std::milli> time =
            std::chrono::steady_clock::now() - start;
        times.push_back(time.count() / static_cast<double>(load.updates.size()));
    }
    std::nth_element(times.begin(), times.begin() + rounds / 2, times.end());
    return {data.data().size() / load.updates.size(), times[static_cast<std::size_t>(rounds) / 2]};
}

}  // namespace

/**
 * Start the program.
 * @param count   The number of arguments.
 * @param values  The arguments: the number of measurements (optional), and a
 *                part of an encoding name to measure only that encoding (optional).
 */
int main(int count, char** values) {
    struct Item {
        const char* name;
        std::int32_t number;
        TightFilter filter;
    };
    constexpr Item kItems[] = {
        {"raw", enc::kRaw, TightFilter::Automatic},
        {"rre", enc::kRre, TightFilter::Automatic},
        {"hextile", enc::kHextile, TightFilter::Automatic},
        {"zlib", enc::kZlib, TightFilter::Automatic},
        {"trle", enc::kTrle, TightFilter::Automatic},
        {"zrle", enc::kZrle, TightFilter::Automatic},
        {"tight", enc::kTight, TightFilter::Automatic},
        {"tight-gradient", enc::kTight, TightFilter::Gradient},
    };
    const int rounds = count > 1 ? std::max(1, std::atoi(values[1])) : 15;
    const std::string wanted = count > 2 ? values[2] : "";
    std::printf("%-12s %-15s %12s %12s\n", "load", "encoding", "KB/update", "ms/update");
    for (const Load& load : makeLoads()) {
        for (const Item& item : kItems) {
            if (std::string(item.name).find(wanted) == std::string::npos) continue;
            const Result result = measure(load, item.number, item.filter, rounds);
            std::printf("%-12s %-15s %12.1f %12.3f\n", load.name, item.name,
                        static_cast<double>(result.bytes) / 1000, result.milliseconds);
        }
    }
    return 0;
}
