// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/tcp_listener.h"

#include <string>
#include <thread>

#include "socket.h"
#include "solidvnc/base/error.h"

#ifndef _WIN32
#include <cerrno>
#include <netinet/in.h>
#endif

namespace solidvnc {

using namespace net;

namespace {

constexpr int kQueue = 128;     // If the queue is full, a client waits one second or more.
constexpr int kAttempts = 20;  // The attempts to find a port that is free for all addresses.
constexpr std::chrono::milliseconds kStep{200};

/**
 * Change the port of an address.
 * @param address  The address.
 * @param port     The port.
 */
void setPort(Address& address, std::uint16_t port) {
    // The port is at the same position in the two address families.
    reinterpret_cast<sockaddr_in*>(&address.storage)->sin_port = htons(port);
}

/**
 * Get the local port of a socket.
 * @param handle  The socket.
 */
std::uint16_t localPort(Handle handle) {
    Address address;
    socklen_t length = sizeof address.storage;
    getsockname(handle, reinterpret_cast<sockaddr*>(&address.storage), &length);
    return address.endpoint().port;
}

/**
 * Open one socket for each local address.
 * @param address  The address. Port 0 is a free port.
 * @param sockets  Gets the sockets, which listen.
 * @param port     Gets the port.
 * @param error    Gets the last error of the system, or 0.
 * @return False if one of the addresses cannot use the port.
 */
bool openSockets(const Endpoint& address, std::vector<SocketOwner>& sockets, std::uint16_t& port, int& error) {
    sockets.clear();
    port = 0;
    for (Address& item : resolve(address)) {
        SocketOwner socket(::socket(item.storage.ss_family, SOCK_STREAM, IPPROTO_TCP));
        if (socket.get() == INVALID_SOCKET) {
            error = lastError();
            continue;  // The system does not have this address family.
        }
        if (item.storage.ss_family == AF_INET6) enable(socket.get(), IPPROTO_IPV6, IPV6_V6ONLY);
#ifdef _WIN32
        // Without this option, a different program can take the port.
        enable(socket.get(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE);
#else
        // Permit a new start while old connections close.
        enable(socket.get(), SOL_SOCKET, SO_REUSEADDR);
#endif
        if (address.port == 0 && port != 0) setPort(item, port);
        if (bind(socket.get(), item.get(), static_cast<socklen_t>(item.length)) != 0 ||
            listen(socket.get(), kQueue) != 0) {
            error = lastError();
#ifndef _WIN32
            // IPv6 can be off, although the system knows it.
            if (error == EADDRNOTAVAIL && address.host.empty()) continue;
#endif
            return false;
        }
        // A connection can go away before accept(), which must not wait then.
        setNonBlocking(socket.get());
        if (port == 0) port = localPort(socket.get());
        sockets.push_back(std::move(socket));
    }
    return true;
}

}  // namespace

TcpListener::TcpListener(const Endpoint& address) {
    start();
    std::vector<SocketOwner> sockets;
    int error = 0;
    // The system selects a port that is free for the first address. A different program can use it with the second one.
    const int attempts = address.port == 0 ? kAttempts : 1;
    for (int i = 1; !openSockets(address, sockets, port_, error); ++i) {
        if (i == attempts) {
            throw NetworkError("Cannot listen on port " + std::to_string(address.port) + ": " + errorText(error));
        }
    }
    if (sockets.empty()) {
        throw NetworkError("Cannot listen on " + address.host + ": " +
                           (error ? errorText(error) : "The address is not known."));
    }
    handles_.reserve(sockets.size());
    for (SocketOwner& socket : sockets) {
        handles_.push_back(static_cast<std::intptr_t>(socket.release()));
    }
}

TcpListener::~TcpListener() {
    for (const std::intptr_t handle : handles_) closeHandle(static_cast<Handle>(handle));
}

std::unique_ptr<TcpStream> TcpListener::accept() {
    const std::vector<Handle> handles(handles_.begin(), handles_.end());
    while (!stopped_) {
        const Handle ready = wait(handles, Event::Readable, kStep);
        if (ready == INVALID_SOCKET) continue;
        Address address;
        socklen_t length = sizeof address.storage;
        SocketOwner socket(
            ::accept(ready, reinterpret_cast<sockaddr*>(&address.storage), &length));
        if (socket.get() == INVALID_SOCKET) {
            // Too many open files, or a connection that went away. Try again later.
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        std::unique_ptr<TcpStream> stream(
            new TcpStream(static_cast<std::intptr_t>(socket.get()), address.endpoint()));
        socket.release();
        return stream;
    }
    return nullptr;
}

}  // namespace solidvnc
