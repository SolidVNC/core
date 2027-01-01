// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/udp_socket.h"

#include <algorithm>
#include <string>

#include "socket.h"
#include "solidvnc/base/error.h"

#ifndef _WIN32
#include <netinet/in.h>
#endif

namespace solidvnc {

using namespace net;

namespace {

/** The largest UDP packet. */
constexpr std::size_t kMaxPacket = 65535;

}  // namespace

UdpSocket::UdpSocket(const Endpoint& endpoint) {
    start();
    std::string message = "the name is not known";
    for (const Address& address : resolve(endpoint)) {
        SocketOwner owner(socket(address.storage.ss_family, SOCK_DGRAM, IPPROTO_UDP));
        // A UDP socket with a connection ignores the packets of other computers.
        if (owner.get() == INVALID_SOCKET ||
            ::connect(owner.get(), address.get(), static_cast<socklen_t>(address.length)) != 0) {
            message = errorText(lastError());
            continue;
        }
        setNonBlocking(owner.get());
        handle_ = static_cast<std::intptr_t>(owner.release());
        return;
    }
    throw NetworkError("Cannot use the address " + endpoint.host + ": " + message);
}

UdpSocket::~UdpSocket() { closeHandle(static_cast<Handle>(handle_)); }

void UdpSocket::send(std::span<const std::uint8_t> packet) {
    const auto sent = ::send(static_cast<Handle>(handle_),
                             reinterpret_cast<const char*>(packet.data()),
                             static_cast<int>(packet.size()), 0);
    if (sent < 0) throw NetworkError(errorText(lastError()));
}

std::vector<std::uint8_t> UdpSocket::receive(std::chrono::milliseconds timeout) {
    const auto socket = static_cast<Handle>(handle_);
    const auto end = std::chrono::steady_clock::now() + timeout;
    std::vector<std::uint8_t> packet(kMaxPacket);
    for (;;) {
        const auto got = recv(socket, reinterpret_cast<char*>(packet.data()),
                              static_cast<int>(packet.size()), 0);
        if (got >= 0) {
            packet.resize(static_cast<std::size_t>(got));
            return packet;
        }
        const int code = lastError();
        if (!interrupted(code) && !inProgress(code)) throw NetworkError(errorText(code));
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            end - std::chrono::steady_clock::now());
        if (left.count() <= 0) throw TimeoutError("The computer did not answer in time.");
        wait({&socket, 1}, Event::Readable, left);
    }
}

}  // namespace solidvnc
