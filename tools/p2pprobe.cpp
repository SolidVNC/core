// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Connects two computers that are behind routers, and measures the connection.
// Refer to docs/direct-connections.md.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "solidvnc/base/endpoint.h"
#include "solidvnc/p2p/direct_connection.h"
#include "solidvnc/p2p/gateway.h"

using namespace solidvnc;

namespace {

constexpr std::uint16_t kStunPort = 3478, kTurnTlsPort = 5349;

/** Tell the user how to use the program, then stop. */
[[noreturn]] void usage() {
    std::fputs(
        "usage: p2pprobe client|server [options]\n"
        "Start the program on two computers, one as the client and one as the server.\n"
        "Each program writes one line. Give this line to the other program.\n"
        "With a gateway, only the client needs the line of the server.\n"
        "  -g HOST[::PORT]                use a gateway. The server then writes its code\n"
        "  -c CODE                        the code of the server, for the client with a gateway\n"
        "  -s HOST[::PORT]                a STUN server\n"
        "  -t USER:PASSWORD@HOST[::PORT]  a TURN server\n"
        "  -T USER:PASSWORD@HOST[::PORT]  a TURN server that the program reaches with TCP\n"
        "  -L USER:PASSWORD@HOST[::PORT]  a TURN server that the program reaches with TLS\n"
        "  -r yes                         use only the TURN server\n"
        "  -m MEGABYTES                   the data that the server sends (default 10)\n",
        stderr);
    std::exit(2);
}

/**
 * Read a server with its user.
 * @param text       The text in the form of the option -t.
 * @param transport  How to reach the server.
 */
p2p::TurnServer parseTurnServer(const std::string& text, p2p::TurnTransport transport) {
    const std::size_t at = text.rfind('@'), colon = text.find(':');
    if (at == std::string::npos || colon > at) usage();
    const std::uint16_t port = transport == p2p::TurnTransport::Tls ? kTurnTlsPort : kStunPort;
    return {parseEndpoint(text.substr(at + 1), port), text.substr(0, colon), text.substr(colon + 1, at - colon - 1), transport};
}

/**
 * Receive the data and one byte after it, and write the results.
 * @param connection  The connection.
 * @param size        The number of bytes.
 */
void receive(p2p::DirectConnection& connection, std::size_t size) {
    using Clock = std::chrono::steady_clock;
    std::vector<std::uint8_t> data(64 * 1024);
    const auto start = Clock::now();
    connection.write(std::vector<std::uint8_t>{1});
    Clock::duration answer{};
    for (std::size_t got = 0; got < size;) {
        const std::size_t part = connection.readSome(data);
        if (part == 0) throw std::runtime_error("The connection ended early.");
        if (got == 0) answer = Clock::now() - start;
        got += part;
    }
    const std::chrono::duration<double> time = Clock::now() - start;
    const char* const names[] = {"local", "public", "relayed"};
    std::printf("path %s, first answer %.1f ms, %.1f Mbit/s\n", names[static_cast<int>(connection.path())],
                std::chrono::duration<double, std::milli>(answer).count(), static_cast<double>(size) * 8e-6 / time.count());
}

/**
 * Send the data, and wait for the end of the connection.
 * @param connection  The connection.
 * @param size        The number of bytes.
 */
void send(p2p::DirectConnection& connection, std::size_t size) {
    std::uint8_t start = 0;
    if (connection.readSome(std::span(&start, 1)) == 1) connection.write(std::vector<std::uint8_t>(size));
    // The client closes the connection after all data.
    connection.readSome(std::span(&start, 1));
}

/**
 * Connect with lines that the user copies.
 * @param role     The side.
 * @param options  The settings.
 */
std::unique_ptr<p2p::DirectConnection> connectByHand(p2p::DirectRole role, const p2p::DirectOptions& options) {
    auto connection = std::make_unique<p2p::DirectConnection>(role, options);
    std::cout << connection->offer() << std::endl;
    std::string other;
    std::getline(std::cin, other);
    connection->connect(other);
    return connection;
}

/**
 * Connect through a gateway.
 * @param role     The side.
 * @param options  The settings.
 * @param code     The code of the server, for the client.
 */
std::unique_ptr<p2p::DirectConnection> connectByGateway(p2p::DirectRole role, p2p::GatewayOptions options,
                                                        const std::string& code) {
    // This is a test program, thus it only shows the identity.
    options.trust = [](const ServerIdentity& identity) {
        std::fprintf(stderr, "gateway: %s\n", identity.catchphrase.c_str());
        return true;
    };
    if (role == p2p::DirectRole::Client) return p2p::GatewayClient(std::move(options)).connect(code);
    p2p::GatewayHost host(std::move(options), {}, [](const p2p::GatewayState& state) {
        if (!state.problem.empty()) std::fprintf(stderr, "%s\n", state.problem.c_str());
        if (!state.oneTimeCode.empty()) std::cout << p2p::formatGatewayCode(state.oneTimeCode) << std::endl;
    });
    host.useOneTimeCode(true);
    return host.accept().connection;
}

}  // namespace

/**
 * Connect and send data.
 * @param count   The number of arguments.
 * @param values  The arguments.
 * @return 0 for success.
 */
int main(int count, char** values) {
    if (count < 2 || count % 2 != 0) usage();
    const std::string side = values[1];
    if (side != "client" && side != "server") usage();
    const auto role = side == "client" ? p2p::DirectRole::Client : p2p::DirectRole::Server;
    p2p::GatewayOptions gateway;
    p2p::DirectOptions& options = gateway.direct;
    std::string code;
    std::size_t size = 10'000'000;
    try {
        for (int i = 2; i < count; i += 2) {
            const std::string option = values[i], value = values[i + 1];
            if (option == "-g") gateway.gateway = parseEndpoint(value, p2p::kGatewayPort);
            else if (option == "-c") code = value;
            else if (option == "-s") options.stunServers.push_back(parseEndpoint(value, kStunPort));
            else if (option == "-t") options.turnServers.push_back(parseTurnServer(value, p2p::TurnTransport::Udp));
            else if (option == "-T") options.turnServers.push_back(parseTurnServer(value, p2p::TurnTransport::Tcp));
            else if (option == "-L") options.turnServers.push_back(parseTurnServer(value, p2p::TurnTransport::Tls));
            else if (option == "-r") options.relayOnly = value == "yes";
            else if (option == "-m") size = static_cast<std::size_t>(std::stoul(value)) * 1'000'000;
            else usage();
        }
        const auto connection = gateway.gateway.port == 0 ? connectByHand(role, options) : connectByGateway(role, gateway, code);
        (role == p2p::DirectRole::Client ? receive : send)(*connection, size);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "error: %s\n", error.what());
        return 1;
    }
    return 0;
}
