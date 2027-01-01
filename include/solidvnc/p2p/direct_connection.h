// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "solidvnc/base/endpoint.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::p2p {

/** How this computer reaches a TURN server. */
enum class TurnTransport {
    Udp,
    Tcp,  ///< For a network that blocks UDP.
    Tls,  ///< For a network that permits only encrypted connections.
};

/** A server that forwards the data if there is no direct path (TURN). */
struct TurnServer {
    Endpoint address;  ///< The usual port is 3478, or 5349 with TLS.
    std::string userName;
    std::string password;
    TurnTransport transport = TurnTransport::Udp;
};

/** The settings of a direct connection. */
struct DirectOptions {
    std::vector<Endpoint> stunServers;  ///< The servers that tell the public address. The usual port is 3478.
    std::vector<TurnServer> turnServers;
    bool relayOnly = false;  ///< Use only a TURN server, and do not tell the other computer the addresses of this one.
    std::chrono::seconds timeout{30};  ///< The time to find a path.
};

/** The side of the connection. The two computers must have different ones. */
enum class DirectRole { Client, Server };

/** The path that the data uses. */
enum class DirectPath {
    Local,    ///< The two computers are in one network.
    Public,   ///< The data goes directly through the routers.
    Relayed,  ///< A TURN server forwards the data.
};

/**
 * A connection between two computers that are behind routers.
 *
 * 1. Each computer makes this object, and calls offer().
 * 2. The two computers exchange the offers through a service that the two can
 *    reach. An offer contains secrets, thus this service needs an encrypted
 *    connection.
 * 3. Each computer calls connect() with the offer of the other one.
 *
 * The connection itself does not encrypt the data. Always use TLS in it, and
 * examine the identity of the server, as on a TCP connection.
 */
class DirectConnection final : public Stream {
public:
    /**
     * Start to look for the addresses of this computer.
     * @param role     The side.
     * @param options  The settings.
     */
    DirectConnection(DirectRole role, DirectOptions options);

    /** End the connection. The function waits a short time for data that is not delivered. */
    ~DirectConnection() override;
    DirectConnection(const DirectConnection&) = delete;
    DirectConnection& operator=(const DirectConnection&) = delete;

    /**
     * Get the data for the other computer. The function can wait some seconds.
     * @return A text with letters, numbers, "-" and "_".
     * @throws NetworkError  This computer has no network, or shutdown() occurred.
     */
    std::string offer();

    /**
     * Connect to the other computer. Call offer() first.
     * @param offer  The offer of the other computer.
     * @throws ProtocolError  The offer is not correct.
     * @throws NetworkError   There is no path, or shutdown() occurred.
     */
    void connect(std::string_view offer);

    /** Get the path. It can become better during the connection. */
    DirectPath path() const;

    std::size_t readSome(std::span<std::uint8_t> out) override;
    void write(std::span<const std::uint8_t> data) override;
    void shutdown() noexcept override;

private:
    class Worker;
    std::unique_ptr<Worker> worker_;
};

}  // namespace solidvnc::p2p
