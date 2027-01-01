// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/tcp_stream.h"

#include <algorithm>
#include <climits>
#include <string>
#include <thread>
#include <vector>

#include "socket.h"
#include "solidvnc/base/error.h"
#include "system.h"

#ifndef _WIN32
#include <netinet/in.h>
#include <netinet/tcp.h>
#endif

namespace solidvnc {

using namespace net;

namespace {

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

/**
 * The maximum time of one wait for data. On Windows and on old systems, shutdown()
 * does not always wake a wait in a different thread, thus the thread must look
 * at short intervals.
 */
#if defined(_WIN32) || defined(SOLIDVNC_COOPERATIVE_THREADS)
constexpr std::chrono::milliseconds kWaitStep{100};
#else
constexpr std::chrono::milliseconds kWaitStep = std::chrono::hours(1);
#endif

/**
 * Get the pending error of a socket.
 * @param handle  The socket.
 */
int pendingError(Handle handle) {
    int code = 0;
    socklen_t length = sizeof code;
    if (getsockopt(handle, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&code), &length) != 0) {
        return lastError();
    }
    return code;
}

/**
 * Stop the attempt to connect if a different thread asked for it.
 * @param stop  The value that the other thread sets. It can be null.
 * @throws CancelledError  The value is true.
 */
void checkStop(const std::atomic<bool>* stop) {
    if (stop != nullptr && *stop) throw CancelledError("The user stopped the connection.");
}

/**
 * Wait for a new connection in short steps, so that it can stop.
 * @param handle   The socket.
 * @param timeout  The maximum time.
 * @param stop     The value that stops the wait. It can be null.
 * @return True if the connection is complete or has failed before the timeout.
 */
bool waitOrStop(Handle handle, std::chrono::milliseconds timeout, const std::atomic<bool>* stop) {
    constexpr std::chrono::milliseconds kStep{100};
    const auto end = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            end - std::chrono::steady_clock::now());
        if (left.count() <= 0) return false;
        if (wait({&handle, 1}, Event::Connected, stop ? std::min(left, kStep) : left) == handle) {
            return true;
        }
        checkStop(stop);
    }
}

/**
 * Try to connect to one address.
 * @param address  The address.
 * @param timeout  The maximum time.
 * @param stop     The value that stops the attempt. It can be null.
 * @param message  The error text, if the function fails.
 * @return The socket, or INVALID_SOCKET.
 */
Handle tryConnect(const Address& address, std::chrono::milliseconds timeout,
                  const std::atomic<bool>* stop, std::string& message) {
    checkStop(stop);
    const Handle handle = socket(address.storage.ss_family, SOCK_STREAM, IPPROTO_TCP);
    if (handle == INVALID_SOCKET) {
        message = errorText(lastError());
        return handle;
    }
    SocketOwner owner(handle);
    setNonBlocking(handle);
    int code = 0;
    if (::connect(handle, address.get(), static_cast<socklen_t>(address.length)) != 0) {
        code = lastError();
        if (inProgress(code)) {
            if (!waitOrStop(handle, timeout, stop)) {
                message = "The computer did not answer in time.";
                return INVALID_SOCKET;
            }
            code = pendingError(handle);
        }
    }
    if (code != 0) {
        message = errorText(code);
        return INVALID_SOCKET;
    }
    return owner.release();
}

}  // namespace

void TcpStream::prepare() { start(); }

std::unique_ptr<TcpStream> TcpStream::connect(const Endpoint& endpoint,
                                              std::chrono::milliseconds timeout,
                                              const std::atomic<bool>* stop) {
    start();
    const std::vector<Address> addresses = resolve(endpoint);
    const std::string problem = startProblem();
    if (addresses.empty()) {
        throw NetworkError(problem.empty() ? "Cannot find the computer " + endpoint.host + "." : problem);
    }
    std::string message;
    for (const Address& address : addresses) {
        const Handle handle = tryConnect(address, timeout, stop, message);
        if (handle != INVALID_SOCKET) {
            return std::unique_ptr<TcpStream>(
                new TcpStream(static_cast<std::intptr_t>(handle), address.endpoint()));
        }
    }
    throw NetworkError(problem.empty() ? "Cannot connect to " + endpoint.host + ": " + message : problem);
}

TcpStream::TcpStream(std::intptr_t handle, Endpoint remote)
    : handle_(handle), remote_(std::move(remote)) {
    const auto socket = static_cast<Handle>(handle_);
    // On Linux, an accepted connection does not get the mode of its listener.
    setNonBlocking(socket);
    // Send small messages, for example mouse movements, without a delay.
    enable(socket, IPPROTO_TCP, TCP_NODELAY);
    // Find a connection that ended without a message, for example after a power failure.
    enable(socket, SOL_SOCKET, SO_KEEPALIVE);
#ifdef SO_NOSIGPIPE
    enable(socket, SOL_SOCKET, SO_NOSIGPIPE);
#endif
}

TcpStream::~TcpStream() { closeHandle(static_cast<Handle>(handle_)); }

void TcpStream::waitAfter(int code, net::Event event) const {
    if (interrupted(code)) return;
    if (!inProgress(code)) throw NetworkError(errorText(code));
#ifdef SOLIDVNC_COOPERATIVE_THREADS
    // The network of DOS can tell that the socket is ready, although it has no
    // memory for the data. Then wait() returns immediately, and the thread that
    // must read the data would get no time.
    std::this_thread::yield();
#endif
    const auto socket = static_cast<Handle>(handle_);
    wait({&socket, 1}, event, kWaitStep);
}

std::size_t TcpStream::readSome(std::span<std::uint8_t> out) {
#ifdef SOLIDVNC_COOPERATIVE_THREADS
    // Here, a thread operates until it waits. With a fast server, the reader
    // would never wait, and the interface would get no time.
    std::this_thread::yield();
#endif
    const auto size = static_cast<int>(std::min<std::size_t>(out.size(), INT_MAX));
    for (;;) {
        const auto got = recv(static_cast<Handle>(handle_), reinterpret_cast<char*>(out.data()),
                              size, 0);
        if (got >= 0) return static_cast<std::size_t>(got);
        const int code = lastError();
        if (stopped_) return 0;
        waitAfter(code, Event::Readable);
    }
}

void TcpStream::write(std::span<const std::uint8_t> data) {
    while (!data.empty()) {
        const auto size = static_cast<int>(std::min<std::size_t>(data.size(), INT_MAX));
        const auto sent = send(static_cast<Handle>(handle_),
                               reinterpret_cast<const char*>(data.data()), size, kSendFlags);
        if (sent >= 0) {
            data = data.subspan(static_cast<std::size_t>(sent));
            continue;
        }
        const int code = lastError();
        if (stopped_) throw NetworkError("The connection is closed.");
        waitAfter(code, Event::Writable);
    }
}

void TcpStream::shutdown() noexcept {
    stopped_ = true;
    ::shutdown(static_cast<Handle>(handle_), kStopBoth);
}

}  // namespace solidvnc
