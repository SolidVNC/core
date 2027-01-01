// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Examines Citrix servers, opens a test session, and records the session of
// a different client. Refer to docs/ica.md.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

#include "probe.h"
#include "solidvnc/base/endpoint.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/files.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/base/relay.h"
#include "solidvnc/base/tcp_listener.h"
#include "solidvnc/base/tcp_stream.h"
#include "solidvnc/ica/browser.h"
#include "solidvnc/ica/client_session.h"
#include "solidvnc/ica/framing.h"

using namespace solidvnc;

namespace {

/** Tell the user how to use the program, then stop. */
[[noreturn]] void usage() {
    std::fprintf(
        stderr,
        "usage: icaprobe detect HOST[::PORT]      tell if the server speaks ICA\n"
        "       icaprobe servers HOST[::PORT]     list the servers of an old Citrix farm\n"
        "       icaprobe apps HOST[::PORT]        list the published applications\n"
        "       icaprobe record FILE HOST[::PORT] [LOCAL-PORT]\n"
        "           Record one session. Connect the other client to this computer,\n"
        "           at LOCAL-PORT (default 1494).\n"
        "       icaprobe open [options] HOST[::PORT]\n"
        "           Open a session, send the input, and write the picture.\n"
        "       icaprobe replay FILE [PICTURE]\n"
        "           Show the picture of a recording in a PPM file.\n"
        "A recording contains the password and the screen. Use a test account.\n"
        "\nThe options of \"open\":\n"
        "  -n COLORS the number of colors: 16, 256, 32768 or 16777216 (the default)\n"
        "  -r FILE   write a recording of the session\n"
        "%s",
        kProbeHelp);
    std::exit(2);
}

/**
 * Write a name from the network. Control characters become question marks,
 * because they can change the terminal.
 * @param name  The name.
 */
void printName(std::string name) {
    for (char& c : name) {
        if (static_cast<unsigned char>(c) < ' ' || c == 0x7F) c = '?';
    }
    std::puts(name.c_str());
}

/**
 * Tell if a server speaks ICA.
 * @param server  The server.
 * @return The exit code: 0 for an ICA server, or 1.
 */
int detect(const Endpoint& server) {
    const auto stream = TcpStream::connect(server);
    auto answer = std::async(std::launch::async, [&] { return ica::readGreeting(*stream); });
    if (answer.wait_for(std::chrono::seconds(5)) != std::future_status::ready) stream->shutdown();
    const bool found = answer.get();
    std::puts(found ? "This is an ICA server." : "This is not an ICA server.");
    return found ? 0 : 1;
}

/**
 * Write a list of an ICA Browser service.
 * @param server  The server.
 * @param list    The list.
 * @return The exit code.
 */
int showList(const Endpoint& server, ica::BrowserList list) {
    for (const std::string& name : ica::browse(server, list)) printName(name);
    return 0;
}

/**
 * Record one session between a different client and a server.
 * @param file    The recording.
 * @param server  The server.
 * @param port    The local port for the client.
 * @return The exit code.
 */
int record(const std::string& file, const Endpoint& server, std::uint16_t port) {
    // Only programs on this computer can connect.
    TcpListener listener({"127.0.0.1", port});
    std::printf("Connect the client to 127.0.0.1, port %d.\n", listener.port());
    std::fflush(stdout);
    const auto client = listener.accept();
    std::ostringstream data;
    {
        RecordingStream recorded(TcpStream::connect(server), data);
        relay(*client, recorded);
    }
    writeFile(file, data.str(), FileAccess::Owner);
    std::printf("The recording is in %s.\n", file.c_str());
    return 0;
}

/**
 * Open a session, and write its picture.
 * @param count   The number of arguments, with the command.
 * @param values  The arguments. The first one is the command.
 * @return The exit code.
 */
int open(int count, char** values) {
    ProbeOptions options;
    ica::ClientOptions client;
    std::string recordingPath;
    const bool correct =
        readArguments(count, values, options, [&](char letter, const std::string& value) {
            if (letter == 'n') client.colors = std::atoi(value.c_str());
            if (letter == 'r') recordingPath = value;
            return letter == 'n' || letter == 'r';
        });
    if (!correct) usage();
    // The client selects the size when it connects.
    if (options.size.area() != 0) client.screen = std::exchange(options.size, {});
    std::ofstream recording;
    std::unique_ptr<Stream> stream = TcpStream::connect(parseEndpoint(options.address, ica::kPort));
    if (!recordingPath.empty()) {
        recording.open(recordingPath, std::ios::binary);
        stream = std::make_unique<RecordingStream>(std::move(stream), recording);
    }
    Probe events;
    events.useCredentials({});  // The user can then sign in on the remote screen.
    ica::ClientSession session(std::move(stream), events, client);
    return operate("icaprobe", session, events, options);
}

/**
 * Find the key of the Basic encryption in a recording.
 * @param client  The data of the client.
 */
std::optional<std::uint8_t> findKey(const std::vector<std::uint8_t>& client) {
    // A buffer of three bytes: the type, a zero and the key.
    constexpr std::uint8_t kStart[] = {3, 0, 4, 0};
    const auto found =
        std::search(client.begin(), client.end(), std::begin(kStart), std::end(kStart));
    if (client.end() - found <= std::ssize(kStart)) return std::nullopt;
    return found[std::ssize(kStart)];
}

/**
 * Decode a recording.
 * @param file     The recording.
 * @param picture  The file for the last picture, or an empty text.
 * @return The exit code.
 */
int replay(const std::string& file, const std::string& picture) {
    const std::optional<std::string> data = readFile(file);
    if (!data) throw std::runtime_error("Cannot read the recording.");
    std::istringstream input(*data);
    auto stream = std::make_unique<ReplayStream>(input);
    ica::ClientOptions options;
    options.basicKey = findKey(stream->expected());
    Probe events;
    events.useCredentials({});
    ica::ClientSession session(std::move(stream), events, options);
    const SessionResult result = session.run();
    std::printf("updates: %d\nend: %s\n", events.updates(), result.message.c_str());
    if (events.updates() > 0 && !picture.empty()) writePicture(events.picture(), picture);
    return result.reason == EndReason::ServerClosed ? 0 : 1;
}

}  // namespace

/**
 * Operate the program.
 * @param count   The number of arguments.
 * @param values  The arguments.
 */
int main(int count, char** values) {
    const std::string command = count > 1 ? values[1] : "";
    try {
        if (command == "record" && (count == 4 || count == 5)) {
            const int port = count == 5 ? std::atoi(values[4]) : ica::kPort;
            if (port < 0 || port > 65535) usage();
            return record(values[2], parseEndpoint(values[3], ica::kPort),
                          static_cast<std::uint16_t>(port));
        }
        if (command == "open") return open(count - 1, values + 1);
        if (command == "replay" && (count == 3 || count == 4)) {
            return replay(values[2], count == 4 ? values[3] : "");
        }
        if (count != 3) usage();
        if (command == "detect") return detect(parseEndpoint(values[2], ica::kPort));
        const Endpoint browser = parseEndpoint(values[2], ica::kBrowserPort);
        if (command == "servers") return showList(browser, ica::BrowserList::Servers);
        if (command == "apps") return showList(browser, ica::BrowserList::Applications);
        usage();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "icaprobe: %s\n", error.what());
        return 1;
    }
}
