// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A test client for RDP. It operates as vncprobe. Refer to docs/testing.md.
#include <cstdio>
#include <string>

#include "probe.h"
#include "solidvnc/rdp/client_session.h"

using namespace solidvnc;

/**
 * Start the program.
 * @param count   The number of arguments.
 * @param values  The arguments.
 */
int main(int count, char** values) {
    ProbeOptions options;
    const auto refuseOther = [](char, const std::string&) { return false; };
    if (!readArguments(count, values, options, refuseOther)) {
        std::fprintf(stderr, "usage: rdpprobe [options] HOST[::PORT]\n%s", kProbeHelp);
        return 2;
    }
    try {
        rdp::ClientOptions client;
        client.minimumKeyBits = options.minimumKeyBits;
        client.sound = !options.sound.empty();
        Probe events;
        rdp::ClientSession session(parseEndpoint(options.address, rdp::kDefaultPort), events,
                                   client);
        return operate("rdpprobe", session, events, options);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "rdpprobe: %s\n", error.what());
        return 1;
    }
}
