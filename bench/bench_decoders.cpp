// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the time and the size of each encoding with synthetic loads.
// Refer to docs/benchmarks.md.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "decoder.h"
#include "encoders.h"
#include "loads.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/rfb/encodings.h"

using namespace solidvnc;
using namespace solidvnc::test;
namespace enc = solidvnc::rfb::encoding;

namespace {

/** The largest part of an update, as in the messages of a server. */
constexpr Size kPart{480, 135};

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
        split(update.area, kPart, [&](const Rect& part) { encoder->encode(update.picture, part, data); });
    }
    std::vector<double> times;
    Framebuffer picture;
    picture.resize(kScreen);
    for (int round = 0; round < rounds; ++round) {
        // A new decoder has new compressed streams.
        auto decoders = rfb::makeDecoders();
        const auto decoder = std::find_if(decoders.begin(), decoders.end(), [&](const auto& item) {
            return item->encoding() == number;
        });
        ReplayStream stream({data.data().begin(), data.data().end()});
        ByteReader reader(stream);
        const auto start = std::chrono::steady_clock::now();
        for (const Update& update : load.updates) {
            split(update.area, kPart, [&](const Rect& part) { (*decoder)->decode(reader, part, picture); });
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
        {"zstd", enc::kZstd, TightFilter::Automatic},
        {"tight", enc::kTight, TightFilter::Automatic},
        {"tight-gradient", enc::kTight, TightFilter::Gradient},
    };
    const int rounds = count > 1 ? std::max(1, std::atoi(values[1])) : 15;
    const std::string wanted = count > 2 ? values[2] : "";
    std::printf("%-14s %-15s %12s %12s\n", "load", "encoding", "KB/update", "ms/update");
    for (const Load& load : makeLoads()) {
        for (const Item& item : kItems) {
            if (std::string(item.name).find(wanted) == std::string::npos) continue;
            const Result result = measure(load, item.number, item.filter, rounds);
            std::printf("%-14s %-15s %12.1f %12.3f\n", load.name, item.name,
                        static_cast<double>(result.bytes) / 1000, result.milliseconds);
        }
    }
    return 0;
}
