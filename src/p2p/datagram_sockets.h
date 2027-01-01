// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>

#include "address.h"
#include "solidvnc/base/endpoint.h"

namespace solidvnc::p2p {

/** One UDP socket for IPv4 and one for IPv6. They can send to all computers. */
class DatagramSockets {
public:
    /**
     * Open the sockets.
     * @throws NetworkError  The system has no network.
     */
    DatagramSockets();
    ~DatagramSockets();
    DatagramSockets(const DatagramSockets&) = delete;
    DatagramSockets& operator=(const DatagramSockets&) = delete;

    /** Get the addresses of this computer with the ports of the sockets. */
    std::vector<Address> localAddresses() const;

    /**
     * Send a packet. The network can lose each packet, thus the function gives no error.
     * @param to      The receiver.
     * @param packet  The data.
     */
    void send(const Address& to, ByteView packet);

    /**
     * Wait for a packet.
     * @param timeout  The maximum time. With 0, the function does not wait.
     * @return The sender and the data, or nothing.
     */
    std::optional<std::pair<Address, Bytes>> receive(std::chrono::milliseconds timeout);

    /** Make receive() stop in a different thread. It then gives a packet without data. */
    void wake();

private:
    static constexpr std::intptr_t kNoSocket = -1;

    std::array<std::intptr_t, 2> handles_{kNoSocket, kNoSocket};  ///< For IPv4 and for IPv6.
    std::array<std::uint16_t, 2> ports_{};
};

/**
 * Find the numeric addresses of a server.
 * @param server  The server.
 */
std::vector<Address> findAddresses(const Endpoint& server);

}  // namespace solidvnc::p2p
