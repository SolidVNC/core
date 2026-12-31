// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "solidvnc/base/endpoint.h"
#include "solidvnc/base/tcp_stream.h"

namespace solidvnc {

/** Accepts TCP connections. */
class TcpListener {
public:
    /**
     * Start to listen.
     * @param address  The local address. An empty host is all of the network
     *                 connections, with IPv4 and IPv6. Port 0 is a free port.
     * @throws NetworkError  A different program uses the port, or the address is not local.
     */
    explicit TcpListener(const Endpoint& address);
    ~TcpListener();
    TcpListener(const TcpListener&) = delete;
    TcpListener& operator=(const TcpListener&) = delete;

    /** Get the port. */
    std::uint16_t port() const noexcept { return port_; }

    /**
     * Wait for a connection. Only one thread at a time can call this function.
     * @return The connection, or null after stop().
     */
    std::unique_ptr<TcpStream> accept();

    /** Make accept() stop in less than one second. Any thread can call this function. */
    void stop() noexcept { stopped_ = true; }

private:
    std::vector<std::intptr_t> handles_;  ///< One socket for each address.
    std::uint16_t port_ = 0;
    std::atomic<bool> stopped_{false};
};

}  // namespace solidvnc
