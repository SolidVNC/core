// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the time to decode a session of an RDP server with synthetic loads.
// Refer to docs/benchmarks.md.
#include <cstdio>
#include <cstdlib>
#include <string>

#include "graphics_server.h"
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

/**
 * Measure one update of the full screen, and write the result.
 * @param load     The name of the picture.
 * @param method   The name of the encoding.
 * @param rounds   The number of measurements.
 * @param server   The server, without the update.
 * @param update   Adds the update.
 */
template <class Update>
void measure(const char* load, const std::string& method, int rounds, RdpServer server,
             Update update) {
    // The start of a session is not a part of the result.
    const auto startSize = server.data().size();
    const double start = fastest(rounds, [&] { play(server); });
    update(server);
    const double time = fastest(rounds, [&] { play(server); }) - start;
    std::printf("%-10s %-12s %12.1f %12.3f\n", load, method.c_str(),
                static_cast<double>(server.data().size() - startSize) / 1000, time);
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
    std::printf("%-10s %-12s %12s %12s\n", "load", "method", "KB/update", "ms/update");
    for (const auto& [name, screen] : loads) {
        for (const int bits : kRdpColorBits) {
            measure(name, std::to_string(bits) + " bits", rounds, RdpServer(kScreen, bits),
                    [&](RdpServer& server) { server.draw(reduceColors(screen, bits)); });
        }
        for (const auto& [method, encoding] : kGraphicsEncodings) {
            measure(name, method, rounds, RdpServer(kScreen, 32), [&](RdpServer& server) {
                GraphicsServer(server, kScreen).draw(screen, encoding);
            });
        }
    }
    return 0;
}
