// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/tcp_stream.h"

#include <algorithm>
#include <climits>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "solidvnc/base/error.h"

#ifdef _WIN32
// Winsock 1.1 is in all versions of Windows from 95. Winsock 2 is not in
// the first version of Windows 95, thus the program must not import it.
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace solidvnc {
namespace {

#ifdef _WIN32
using Handle = SOCKET;
constexpr int kSendFlags = 0;
constexpr int kStopBoth = SD_BOTH;

/** Starts Winsock for the life of the program. */
class Winsock {
public:
    /** Start Winsock one time. */
    static void use() { static const Winsock instance; }

private:
    Winsock() {
        WSADATA data;
        if (WSAStartup(MAKEWORD(1, 1), &data) != 0) {
            throw NetworkError("Windows cannot start its network functions.");
        }
    }
    ~Winsock() { WSACleanup(); }
};

/** Get the code of the last socket error. */
int lastError() { return WSAGetLastError(); }

/**
 * Tell if a call stopped before it did its work, and can start again.
 * @param code  The error code.
 */
bool interrupted(int code) { return code == WSAEINTR; }

/**
 * Tell if a connection has started and is not complete.
 * @param code  The error code.
 */
bool inProgress(int code) { return code == WSAEWOULDBLOCK || code == WSAEINPROGRESS; }

/**
 * Get the text of an error code.
 * @param code  The error code.
 */
std::string errorText(int code) {
    char text[256] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   static_cast<DWORD>(code), 0, text, sizeof text, nullptr);
    std::string result = text;
    while (!result.empty() && static_cast<unsigned char>(result.back()) <= ' ') result.pop_back();
    return result.empty() ? "Windows socket error " + std::to_string(code) : result;
}

/**
 * Close a socket.
 * @param handle  The socket.
 */
void closeHandle(Handle handle) { closesocket(handle); }

/**
 * Set if the calls on a socket wait.
 * @param handle  The socket.
 * @param wait    True if the calls must wait.
 */
void setBlocking(Handle handle, bool wait) {
    u_long mode = wait ? 0 : 1;
    ioctlsocket(handle, FIONBIO, &mode);
}

/**
 * Wait until a new connection is complete or has failed.
 * @param handle   The socket.
 * @param timeout  The maximum time.
 * @return True if the wait ended before the timeout.
 */
bool waitConnected(Handle handle, std::chrono::milliseconds timeout) {
    fd_set done, failed;
    FD_ZERO(&done);
    FD_ZERO(&failed);
    FD_SET(handle, &done);
    FD_SET(handle, &failed);
    timeval time{static_cast<long>(timeout.count() / 1000),
                 static_cast<long>(timeout.count() % 1000 * 1000)};
    return select(0, nullptr, &done, &failed, &time) > 0;
}
#else
using Handle = int;
constexpr Handle INVALID_SOCKET = -1;
constexpr int kStopBoth = SHUT_RDWR;
#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

/** Get the code of the last socket error. */
int lastError() { return errno; }

/**
 * Tell if a call stopped before it did its work, and can start again.
 * @param code  The error code.
 */
bool interrupted(int code) { return code == EINTR; }

/**
 * Tell if a connection has started and is not complete.
 * @param code  The error code.
 */
bool inProgress(int code) { return code == EINPROGRESS || code == EINTR; }

/**
 * Get the text of an error code.
 * @param code  The error code.
 */
std::string errorText(int code) { return std::strerror(code); }

/**
 * Close a socket.
 * @param handle  The socket.
 */
void closeHandle(Handle handle) { ::close(handle); }

/**
 * Set if the calls on a socket wait.
 * @param handle  The socket.
 * @param wait    True if the calls must wait.
 */
void setBlocking(Handle handle, bool wait) {
    const int flags = fcntl(handle, F_GETFL, 0);
    fcntl(handle, F_SETFL, wait ? flags & ~O_NONBLOCK : flags | O_NONBLOCK);
}

/**
 * Wait until a new connection is complete or has failed.
 * @param handle   The socket.
 * @param timeout  The maximum time.
 * @return True if the wait ended before the timeout.
 */
bool waitConnected(Handle handle, std::chrono::milliseconds timeout) {
    const auto end = std::chrono::steady_clock::now() + timeout;
    pollfd item{handle, POLLOUT, 0};
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            end - std::chrono::steady_clock::now());
        const int count = poll(&item, 1, static_cast<int>(std::max<long long>(0, left.count())));
        if (count >= 0 || !interrupted(lastError())) return count > 0;
    }
}
#endif

/** One address of a server, for all address families. */
struct Address {
    sockaddr_storage storage{};
    int length = 0;
};

#ifdef _WIN32
/**
 * Make an IPv4 address.
 * @param ip    The address in network byte order.
 * @param port  The port.
 */
Address ipv4Address(const void* ip, std::uint16_t port) {
    Address address;
    sockaddr_in value{};
    value.sin_family = AF_INET;
    value.sin_port = htons(port);
    std::memcpy(&value.sin_addr, ip, sizeof value.sin_addr);
    std::memcpy(&address.storage, &value, sizeof value);
    address.length = sizeof value;
    return address;
}
#endif

/**
 * Find the addresses of a server with getaddrinfo().
 * @param endpoint  The server.
 * @param get       The getaddrinfo() function.
 * @param release   The freeaddrinfo() function.
 */
template <class Get, class Release>
std::vector<Address> resolveWith(const Endpoint& endpoint, Get get, Release release) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* list = nullptr;
    std::vector<Address> result;
    if (get(endpoint.host.c_str(), std::to_string(endpoint.port).c_str(), &hints, &list) != 0) {
        return result;
    }
    for (const addrinfo* item = list; item != nullptr; item = item->ai_next) {
        if (item->ai_addrlen > sizeof(sockaddr_storage)) continue;
        Address address;
        std::memcpy(&address.storage, item->ai_addr, item->ai_addrlen);
        address.length = static_cast<int>(item->ai_addrlen);
        result.push_back(address);
    }
    release(list);
    return result;
}

/**
 * Find the addresses of a server.
 * @param endpoint  The server.
 */
std::vector<Address> resolve(const Endpoint& endpoint) {
#ifdef _WIN32
    // Windows XP and later have getaddrinfo(). Look for it at run time,
    // so that the program also starts on older systems.
    using Get = int(WSAAPI*)(const char*, const char*, const addrinfo*, addrinfo**);
    using Release = void(WSAAPI*)(addrinfo*);
    static const HMODULE library = LoadLibraryA("ws2_32.dll");
    if (library != nullptr) {
        const auto get = reinterpret_cast<Get>(
            reinterpret_cast<void*>(GetProcAddress(library, "getaddrinfo")));
        const auto release = reinterpret_cast<Release>(
            reinterpret_cast<void*>(GetProcAddress(library, "freeaddrinfo")));
        if (get != nullptr && release != nullptr) return resolveWith(endpoint, get, release);
    }
    std::vector<Address> result;
    const unsigned long number = inet_addr(endpoint.host.c_str());
    if (number != INADDR_NONE) {
        result.push_back(ipv4Address(&number, endpoint.port));
    } else if (const hostent* host = gethostbyname(endpoint.host.c_str())) {
        for (char** ip = host->h_addr_list; *ip != nullptr; ++ip) {
            result.push_back(ipv4Address(*ip, endpoint.port));
        }
    }
    return result;
#else
    return resolveWith(endpoint, getaddrinfo, freeaddrinfo);
#endif
}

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

/** Closes a socket, unless a different object takes it. */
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

    /** Get the socket. The caller must close it. */
    Handle release() { return std::exchange(handle_, INVALID_SOCKET); }

private:
    Handle handle_;
};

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
        if (waitConnected(handle, stop != nullptr ? std::min(left, kStep) : left)) return true;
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
    setBlocking(handle, false);
    int code = 0;
    if (::connect(handle, reinterpret_cast<const sockaddr*>(&address.storage),
                  static_cast<socklen_t>(address.length)) != 0) {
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
    setBlocking(handle, true);
    return owner.release();
}

}  // namespace

std::unique_ptr<TcpStream> TcpStream::connect(const Endpoint& endpoint,
                                              std::chrono::milliseconds timeout,
                                              const std::atomic<bool>* stop) {
#ifdef _WIN32
    Winsock::use();
#endif
    const std::vector<Address> addresses = resolve(endpoint);
    if (addresses.empty()) throw NetworkError("Cannot find the computer " + endpoint.host + ".");
    std::string message;
    for (const Address& address : addresses) {
        const Handle handle = tryConnect(address, timeout, stop, message);
        if (handle != INVALID_SOCKET) {
            return std::unique_ptr<TcpStream>(new TcpStream(static_cast<std::intptr_t>(handle)));
        }
    }
    throw NetworkError("Cannot connect to " + endpoint.host + ": " + message);
}

TcpStream::TcpStream(std::intptr_t handle) : handle_(handle) {
    const auto socket = static_cast<Handle>(handle_);
    // Send small messages, for example mouse movements, without a delay.
    const int on = 1;
    setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
#ifdef SO_NOSIGPIPE
    setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
}

TcpStream::~TcpStream() { closeHandle(static_cast<Handle>(handle_)); }

std::size_t TcpStream::readSome(std::span<std::uint8_t> out) {
    const auto size = static_cast<int>(std::min<std::size_t>(out.size(), INT_MAX));
    for (;;) {
        const auto got = recv(static_cast<Handle>(handle_), reinterpret_cast<char*>(out.data()),
                              size, 0);
        if (got >= 0) return static_cast<std::size_t>(got);
        const int code = lastError();
        if (stopped_) return 0;
        if (!interrupted(code)) throw NetworkError(errorText(code));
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
        if (!interrupted(code)) throw NetworkError(errorText(code));
    }
}

void TcpStream::shutdown() noexcept {
    stopped_ = true;
    ::shutdown(static_cast<Handle>(handle_), kStopBoth);
}

}  // namespace solidvnc
