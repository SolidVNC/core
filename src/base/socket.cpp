// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "socket.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "solidvnc/base/error.h"

#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <unistd.h>
#endif
#ifdef __MSDOS__
#include <dosnet.h>

#include <mutex>
#endif

namespace solidvnc::net {

#ifdef _WIN32
namespace {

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

}  // namespace

void start() { Winsock::use(); }

std::string startProblem() { return {}; }

int lastError() { return WSAGetLastError(); }

bool interrupted(int code) { return code == WSAEINTR; }

bool inProgress(int code) { return code == WSAEWOULDBLOCK || code == WSAEINPROGRESS; }

std::string errorText(int code) {
    char text[256] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   static_cast<DWORD>(code), 0, text, sizeof text, nullptr);
    std::string result = text;
    while (!result.empty() && static_cast<unsigned char>(result.back()) <= ' ') result.pop_back();
    return result.empty() ? "Windows socket error " + std::to_string(code) : result;
}

void closeHandle(Handle handle) { closesocket(handle); }

void setNonBlocking(Handle handle) {
    u_long mode = 1;
    ioctlsocket(handle, FIONBIO, &mode);
}

Handle wait(std::span<const Handle> handles, Event event, std::chrono::milliseconds timeout) {
    fd_set ready, failed;
    FD_ZERO(&ready);
    FD_ZERO(&failed);
    for (const Handle handle : handles) {
        FD_SET(handle, &ready);
        FD_SET(handle, &failed);
    }
    timeval time{static_cast<long>(timeout.count() / 1000),
                 static_cast<long>(timeout.count() % 1000 * 1000)};
    const bool readable = event == Event::Readable;
    // The third set shows a failed connection. After the start, it only shows urgent data.
    const bool connected = event == Event::Connected;
    if (select(0, readable ? &ready : nullptr, readable ? nullptr : &ready,
               connected ? &failed : nullptr, &time) > 0) {
        for (const Handle handle : handles) {
            if (FD_ISSET(handle, &ready) || (connected && FD_ISSET(handle, &failed))) return handle;
        }
    }
    return INVALID_SOCKET;
}

#else
#ifdef __MSDOS__
void start() {
    // The function can need many seconds, because it gets an address. All
    // threads wait for the first one.
    static std::once_flag once;
    std::call_once(once, [] { dosnet_init(); });
}

std::string startProblem() {
    switch (dosnet_error) {
        case DOSNET_NO_DRIVER: return "There is no packet driver. Load the packet driver of the network card first.";
        case DOSNET_NO_ADDRESS: return "The network gave no address to this computer.";
        case DOSNET_BAD_CONFIG: return "The file WATTCP.CFG has a value that is not correct.";
        default: return {};
    }
}
#else
void start() {}

std::string startProblem() { return {}; }
#endif

int lastError() { return errno; }

bool interrupted(int code) { return code == EINTR; }

bool inProgress(int code) {
    return code == EINPROGRESS || code == EINTR || code == EAGAIN || code == EWOULDBLOCK;
}

std::string errorText(int code) { return std::strerror(code); }

void closeHandle(Handle handle) { ::close(handle); }

void setNonBlocking(Handle handle) {
    fcntl(handle, F_SETFL, fcntl(handle, F_GETFL, 0) | O_NONBLOCK);
}

Handle wait(std::span<const Handle> handles, Event event, std::chrono::milliseconds timeout) {
    const auto end = std::chrono::steady_clock::now() + timeout;
    const short events = event == Event::Readable ? POLLIN : POLLOUT;
    std::vector<pollfd> items;
    for (const Handle handle : handles) items.push_back({handle, events, 0});
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            end - std::chrono::steady_clock::now());
        const int count = poll(items.data(), static_cast<nfds_t>(items.size()),
                               static_cast<int>(std::max<long long>(0, left.count())));
        if (count < 0 && interrupted(lastError())) continue;
        for (const pollfd& item : items) {
            if (count > 0 && item.revents != 0) return item.fd;
        }
        return INVALID_SOCKET;
    }
}

#endif

namespace {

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
    const char* const host = endpoint.host.empty() ? nullptr : endpoint.host.c_str();
    if (host == nullptr) hints.ai_flags = AI_PASSIVE;
    addrinfo* list = nullptr;
    std::vector<Address> result;
    if (get(host, std::to_string(endpoint.port).c_str(), &hints, &list) != 0) {
        return result;
    }
    for (const addrinfo* item = list; item != nullptr; item = item->ai_next) {
        if (static_cast<std::size_t>(item->ai_addrlen) > sizeof(sockaddr_storage)) continue;
        Address address;
        std::memcpy(&address.storage, item->ai_addr, item->ai_addrlen);
        address.length = static_cast<int>(item->ai_addrlen);
        result.push_back(address);
    }
    release(list);
    return result;
}

/**
 * Write an IPv6 address in its short form (RFC 5952).
 * @param bytes  The 16 bytes of the address.
 */
std::string ipv6Text(const std::uint8_t* bytes) {
    const auto group = [&](int index) { return bytes[index * 2] << 8 | bytes[index * 2 + 1]; };
    // Find the longest run of zeros. The text "::" replaces it.
    int start = 8;
    int length = 1;
    for (int i = 0; i < 8; ++i) {
        int end = i;
        while (end < 8 && group(end) == 0) ++end;
        if (end - i > length) {
            start = i;
            length = end - i;
        }
    }
    std::string text;
    for (int i = 0; i < 8; ++i) {
        if (i == start) {
            text += "::";
            i += length - 1;
            continue;
        }
        if (!text.empty() && text.back() != ':') text += ':';
        char part[8];
        std::snprintf(part, sizeof part, "%x", static_cast<unsigned>(group(i)));
        text += part;
    }
    return text;
}

}  // namespace

Endpoint Address::endpoint() const {
    if (storage.ss_family == AF_INET) {
        sockaddr_in value;
        std::memcpy(&value, &storage, sizeof value);
        const auto* p = reinterpret_cast<const std::uint8_t*>(&value.sin_addr);
        char text[16];
        std::snprintf(text, sizeof text, "%d.%d.%d.%d", p[0], p[1], p[2], p[3]);
        return {text, ntohs(value.sin_port)};
    }
    if (storage.ss_family == AF_INET6) {
        sockaddr_in6 value;
        std::memcpy(&value, &storage, sizeof value);
        return {ipv6Text(reinterpret_cast<const std::uint8_t*>(&value.sin6_addr)),
                ntohs(value.sin6_port)};
    }
    return {};
}

bool enable(Handle handle, int level, int option) {
    const int on = 1;
    return setsockopt(handle, level, option, reinterpret_cast<const char*>(&on), sizeof on) == 0;
}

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
    if (endpoint.host.empty()) {
        const unsigned long any = htonl(INADDR_ANY);
        result.push_back(ipv4Address(&any, endpoint.port));
        return result;
    }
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

}  // namespace solidvnc::net
