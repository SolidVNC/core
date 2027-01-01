// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the time to decode a session of an RDP server with synthetic loads.
// Refer to docs/benchmarks.md.
#include <cstdio>
#include <cstdlib>

#include "loads.h"
#include "rdp_server.h"
#include "solidvnc/base/recording.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/**
 * Operate a session.
 * @param server  The server.
 */
void play(const RdpServer& server) {
    SessionListener listener;
    PlainRdpSession session(std::make_unique<ReplayStream>(server.data()), listener);
    const SessionResult result = session.run();
    if (result.reason == EndReason::ServerClosed) return;
    std::fprintf(stderr, "bench_rdp: %s\n", result.message.c_str());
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
    const std::pair<const char*, Framebuffer> loads[] = {{"text", textScreen(kScreen)},
                                                         {"photo", photoScreen(kScreen)},
                                                         {"gradient", gradientScreen(kScreen)}};
    std::printf("%-10s %6s %12s %12s\n", "load", "bits", "KB/update", "ms/update");
    for (const auto& [name, screen] : loads) {
        for (const int bits : kRdpColorBits) {
            const Framebuffer picture = reduceColors(screen, bits);
            const RdpServer empty(kScreen, bits);
            RdpServer full(kScreen, bits);
            full.draw(picture);
            // The start of a session is not a part of the result.
            const double start = fastest(rounds, [&] { play(empty); });
            const double time = fastest(rounds, [&] { play(full); }) - start;
            std::printf("%-10s %6d %12.1f %12.3f\n", name, bits,
                        static_cast<double>(full.data().size() - empty.data().size()) / 1000, time);
        }
    }
    return 0;
}
