// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A test client. It connects to a VNC server, waits until the picture is
// stable, then writes the picture to a file. Refer to docs/testing.md.
#include <cstdio>
#include <fstream>
#include <map>
#include <optional>
#include <string>

#include "probe.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/base/tcp_stream.h"
#include "solidvnc/rfb/client_session.h"
#include "solidvnc/rfb/encodings.h"

using namespace solidvnc;

namespace {

constexpr char kHelp[] =
    "usage: vncprobe [options] HOST[:DISPLAY]\n"
    "  -r FILE   write a recording of the session\n"
    "  -e NAME   use only this encoding (raw, copyrect, rre, hextile, zlib, tight,\n"
    "            trle, zrle). Repeat the option for more encodings. h264 adds the\n"
    "            video functions of this computer.\n";

/**
 * Get the number of an encoding.
 * @param name  The name.
 * @return The number, or nothing for an unknown name.
 */
std::optional<std::int32_t> encodingNumber(const std::string& name) {
    namespace enc = rfb::encoding;
    static const std::map<std::string, std::int32_t> numbers{
        {"raw", enc::kRaw},   {"copyrect", enc::kCopyRect}, {"rre", enc::kRre},
        {"hextile", enc::kHextile}, {"zlib", enc::kZlib},   {"tight", enc::kTight},
        {"trle", enc::kTrle}, {"zrle", enc::kZrle}};
    const auto found = numbers.find(name);
    if (found == numbers.end()) return std::nullopt;
    return found->second;
}

/**
 * Operate the program.
 * @param count   The number of arguments.
 * @param values  The arguments.
 * @return The exit code.
 */
int probe(int count, char** values) {
    ProbeOptions options;
    rfb::ClientOptions client;
    std::string recordingPath;
    const bool correct =
        readArguments(count, values, options, [&](char letter, const std::string& value) {
            if (letter == 'r') {
                recordingPath = value;
                return true;
            }
            if (letter == 'e' && value == "h264") {
                client.video = video::systemCodec();
                return client.video != nullptr;
            }
            const std::optional<std::int32_t> number =
                letter == 'e' ? encodingNumber(value) : std::nullopt;
            if (number) client.encodings.push_back(*number);
            return number.has_value();
        });
    if (!correct) {
        std::fprintf(stderr, "%s%s", kHelp, kProbeHelp);
        return 2;
    }
    client.minimumKeyBits = options.minimumKeyBits;

    std::ofstream recording;
    std::unique_ptr<Stream> stream = TcpStream::connect(parseEndpoint(options.address));
    if (!recordingPath.empty()) {
        recording.open(recordingPath, std::ios::binary);
        stream = std::make_unique<RecordingStream>(std::move(stream), recording);
    }
    std::printf("encodings:%s", client.encodings.empty() ? " default" : "");
    for (const std::int32_t number : client.encodings) {
        std::printf(" %ld", static_cast<long>(number));
    }
    std::printf("\n");
    Probe events;
    rfb::ClientSession session(std::move(stream), events, client);
    return operate("vncprobe", session, events, options);
}

}  // namespace

/**
 * Start the program.
 * @param count   The number of arguments.
 * @param values  The arguments.
 */
int main(int count, char** values) {
    try {
        return probe(count, values);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "vncprobe: %s\n", error.what());
        return 1;
    }
}
