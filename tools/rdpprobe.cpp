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
    std::string sound;
    const auto readOther = [&](char letter, const std::string& value) {
        if (letter == 'a') sound = value;
        return letter == 'a';
    };
    if (!readArguments(count, values, options, readOther)) {
        std::fprintf(stderr,
                     "usage: rdpprobe [options] HOST[::PORT]\n"
                     "  -a FILE   play the sound: write its samples to this file\n%s",
                     kProbeHelp);
        return 2;
    }
    try {
        rdp::ClientOptions client;
        client.minimumKeyBits = options.minimumKeyBits;
        client.sound = !sound.empty();
        Probe events;
        if (client.sound) events.writeSound(sound);
        rdp::ClientSession session(parseEndpoint(options.address, rdp::kDefaultPort), events,
                                   client);
        return operate("rdpprobe", session, events, options);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "rdpprobe: %s\n", error.what());
        return 1;
    }
}
