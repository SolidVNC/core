// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The differences between the sockets of Windows and of other systems.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "solidvnc/base/endpoint.h"

#ifdef _WIN32
// Winsock 1.1 is in all versions of Windows from 95. Winsock 2 is not in
// the first version of Windows 95, thus the program must not import it.
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#endif

namespace solidvnc::net {

#ifdef _WIN32
using Handle = SOCKET;
constexpr int kStopBoth = SD_BOTH;
#else
using Handle = int;
constexpr Handle INVALID_SOCKET = -1;
constexpr int kStopBoth = SHUT_RDWR;
#endif

/** Start the network functions of the system. Call this function first. */
void start();

/**
 * Get the reason why there is no network. Only DOS programs start the network
 * hardware themselves, thus the other systems never give a reason.
 * @return The text for the user, or an empty text.
 */
std::string startProblem();

/** Get the code of the last socket error. */
int lastError();

/**
 * Tell if a call stopped before it did its work, and can start again.
 * @param code  The error code.
 */
bool interrupted(int code);

/**
 * Tell if a call on a socket that does not wait had nothing to do yet.
 * @param code  The error code.
 */
bool inProgress(int code);

/**
 * Get the text of an error code.
 * @param code  The error code.
 */
std::string errorText(int code);

/**
 * Close a socket.
 * @param handle  The socket.
 */
void closeHandle(Handle handle);

/**
 * Make the calls on a socket return immediately. Use wait() to wait.
 * @param handle  The socket.
 */
void setNonBlocking(Handle handle);

/** The event that wait() looks for. */
enum class Event {
    Connected,  ///< A new connection is complete or has failed.
    Readable,   ///< There is data, the end of the data, or a new connection for a listener.
    Writable,   ///< The system can accept more data.
};

/**
 * Wait for an event on one of some sockets.
 * @param handles  The sockets.
 * @param event    The event.
 * @param timeout  The maximum time.
 * @return The socket with the event, or INVALID_SOCKET after the timeout.
 */
Handle wait(std::span<const Handle> handles, Event event, std::chrono::milliseconds timeout);

/**
 * Set an option of a socket to 1.
 * @param handle  The socket.
 * @param level   The level of the option.
 * @param option  The option.
 * @return False if the system does not know the option.
 */
bool enable(Handle handle, int level, int option);

/** Owns a socket. */
class SocketOwner {
public:
    /**
     * Own a socket.
     * @param handle  The socket.
     */
    explicit SocketOwner(Handle handle) : handle_(handle) {}
    ~SocketOwner() {
        if (handle_ != INVALID_SOCKET) closeHandle(handle_);
    }
    SocketOwner(const SocketOwner&) = delete;
    SocketOwner& operator=(const SocketOwner&) = delete;
    SocketOwner(SocketOwner&& other) noexcept : handle_(other.release()) {}

    /** Get the socket. The object still owns it. */
    Handle get() const { return handle_; }

    /** Get the socket. The caller must close it. */
    Handle release() { return std::exchange(handle_, INVALID_SOCKET); }

private:
    Handle handle_;
};

/** One address of a computer, for all address families. */
struct Address {
    sockaddr_storage storage{};
    int length = 0;

    /** Get the address in the form that the socket functions use. */
    const sockaddr* get() const { return reinterpret_cast<const sockaddr*>(&storage); }

    /** Get the numeric address and the port. */
    Endpoint endpoint() const;
};

/**
 * Find the addresses of a computer.
 * @param endpoint  The computer. An empty host gives the addresses for a
 *                  listener on all of the network connections.
 */
std::vector<Address> resolve(const Endpoint& endpoint);

}  // namespace solidvnc::net
