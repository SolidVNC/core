// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A test client for our own RDP code. It operates as rdpprobe, which uses
// FreeRDP. Refer to docs/testing.md.
#include <cstdio>
#include <cstdlib>
#include <string>

#include "probe.h"
#include "solidvnc/base/tcp_stream.h"
#include "solidvnc/rdp/native_session.h"

using namespace solidvnc;

/**
 * Start the program.
 * @param count   The number of arguments.
 * @param values  The arguments.
 */
int main(int count, char** values) {
    ProbeOptions options;
    rdp::ClientOptions client;
    const auto readOther = [&](char letter, const std::string& value) {
        if (letter == 'd') client.colorBits = std::atoi(value.c_str());
        return letter == 'd' ||
               (letter == 'g' && std::sscanf(value.c_str(), "%dx%d", &client.desktopSize.width,
                                             &client.desktopSize.height) == 2);
    };
    if (!readArguments(count, values, options, readOther)) {
        std::fprintf(stderr,
                     "usage: nativeprobe [options] HOST[::PORT]\n"
                     "  -d BITS   the number of color bits (default 32)\n"
                     "  -g WxH    the size of the desktop at the start\n%s",
                     kProbeHelp);
        return 2;
    }
    try {
        client.minimumKeyBits = options.minimumKeyBits;
        client.sound = !options.sound.empty();
        const Endpoint server = parseEndpoint(options.address, rdp::kDefaultPort);
        Probe events;
        rdp::NativeSession session(
            server, [](const Endpoint& endpoint) { return TcpStream::connect(endpoint); }, events, client);
        return operate("nativeprobe", session, events, options);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "nativeprobe: %s\n", error.what());
        return 1;
    }
}
