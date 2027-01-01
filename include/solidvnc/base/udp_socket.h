// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <cstdint>
#include <span>
#include <vector>

#include "solidvnc/base/endpoint.h"

namespace solidvnc {

/** Sends packets to one computer, and receives packets only from that computer. */
class UdpSocket {
public:
    /**
     * Select the other computer. This sends no data.
     * @param endpoint  The address. If the name has more than one address, the
     *                  first one that the system can use is selected.
     * @throws NetworkError  The system cannot find or use the address.
     */
    explicit UdpSocket(const Endpoint& endpoint);
    ~UdpSocket();
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    /**
     * Send one packet.
     * @param packet  The data.
     * @throws NetworkError  The system cannot send the packet.
     */
    void send(std::span<const std::uint8_t> packet);

    /**
     * Wait for one packet.
     * @param timeout  The maximum time.
     * @return The data.
     * @throws TimeoutError  No packet came in time.
     * @throws NetworkError  The other computer has no program at the port.
     */
    std::vector<std::uint8_t> receive(std::chrono::milliseconds timeout);

private:
    std::intptr_t handle_;
};

}  // namespace solidvnc
