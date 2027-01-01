// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "datagram_sockets.h"

#include <algorithm>
#include <cstring>

#include "socket.h"
#include "solidvnc/base/error.h"

#ifndef _WIN32
#include <netinet/in.h>
#include <unistd.h>
#endif

namespace solidvnc::p2p {
namespace {

#ifndef _WIN32
using net::INVALID_SOCKET;  // It is a macro on Windows.
#endif

constexpr std::size_t kMaxDatagram = 2048;  // All packets of this library are smaller.
constexpr int kSocketBuffer = 1024 * 1024;

/**
 * Change an address to the form of the socket functions.
 * @param address  The address.
 */
net::Address toNet(const Address& address) {
    net::Address result;
    const auto fill = [&](auto value) {
        std::memcpy(&result.storage, &value, sizeof value);
        result.length = sizeof value;
    };
    if (address.isV6) {
        sockaddr_in6 value{};
        value.sin6_family = AF_INET6;
        value.sin6_port = htons(address.port);
        std::memcpy(&value.sin6_addr, address.ip.data(), 16);
        fill(value);
    } else {
        sockaddr_in value{};
        value.sin_family = AF_INET;
        value.sin_port = htons(address.port);
        std::memcpy(&value.sin_addr, address.ip.data(), 4);
        fill(value);
    }
    return result;
}

/**
 * Change an address from the form of the socket functions.
 * @param address  The address.
 * @return The address, or nothing for a different network.
 */
std::optional<Address> fromNet(const net::Address& address) {
    Address result;
    if (address.storage.ss_family == AF_INET) {
        sockaddr_in value;
        std::memcpy(&value, &address.storage, sizeof value);
        std::memcpy(result.ip.data(), &value.sin_addr, 4);
        result.port = ntohs(value.sin_port);
    } else if (address.storage.ss_family == AF_INET6) {
        sockaddr_in6 value;
        std::memcpy(&value, &address.storage, sizeof value);
        result.isV6 = true;
        std::memcpy(result.ip.data(), &value.sin6_addr, 16);
        result.port = ntohs(value.sin6_port);
    } else {
        return std::nullopt;
    }
    return result;
}

/**
 * Get the address that a socket has on this computer.
 * @param handle  The socket.
 */
std::optional<Address> localAddress(net::Handle handle) {
    net::Address address;
    socklen_t length = sizeof address.storage;
    if (getsockname(handle, reinterpret_cast<sockaddr*>(&address.storage), &length) != 0) return std::nullopt;
    return fromNet(address);
}

/**
 * Tell if only this computer can use an address.
 * @param address  The address.
 */
bool isLoopback(const Address& address) {
    if (!address.isV6) return address.ip[0] == 127;
    return std::all_of(address.ip.begin(), address.ip.end() - 1, [](std::uint8_t byte) { return byte == 0; });
}

/**
 * Get the address that this computer uses for the internet. This sends no data.
 * @param isV6  True for IPv6.
 */
std::optional<Address> internetAddress(bool isV6) {
    // These addresses are for documentation. No computer has them.
    Address target;
    target.isV6 = isV6;
    target.port = 9;
    if (isV6) target.ip = {0x20, 0x01, 0x0D, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    else target.ip = {192, 0, 2, 1};
    const net::SocketOwner owner(socket(isV6 ? AF_INET6 : AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    const net::Address address = toNet(target);
    if (owner.get() == INVALID_SOCKET ||
        ::connect(owner.get(), address.get(), static_cast<socklen_t>(address.length)) != 0) {
        return std::nullopt;
    }
    return localAddress(owner.get());
}

}  // namespace

std::vector<Address> findAddresses(const Endpoint& server) {
    net::start();
    std::vector<Address> result;
    for (const net::Address& item : net::resolve(server)) {
        const auto address = fromNet(item);
        if (address && std::ranges::find(result, *address) == result.end()) result.push_back(*address);
    }
    return result;
}

DatagramSockets::DatagramSockets() {
    net::start();
    for (const bool isV6 : {false, true}) {
        net::SocketOwner owner(socket(isV6 ? AF_INET6 : AF_INET, SOCK_DGRAM, IPPROTO_UDP));
        if (owner.get() == INVALID_SOCKET) continue;
#ifdef IPV6_V6ONLY
        if (isV6) net::enable(owner.get(), IPPROTO_IPV6, IPV6_V6ONLY);
#endif
        for (const int option : {SO_SNDBUF, SO_RCVBUF}) {
            setsockopt(owner.get(), SOL_SOCKET, option, reinterpret_cast<const char*>(&kSocketBuffer), sizeof kSocketBuffer);
        }
        Address any;
        any.isV6 = isV6;
        const net::Address address = toNet(any);
        if (bind(owner.get(), address.get(), static_cast<socklen_t>(address.length)) != 0) continue;
        const auto local = localAddress(owner.get());
        if (!local) continue;
        net::setNonBlocking(owner.get());
        ports_[isV6] = local->port;
        handles_[isV6] = static_cast<std::intptr_t>(owner.release());
    }
    if (handles_[0] == kNoSocket && handles_[1] == kNoSocket) {
        const std::string problem = net::startProblem();
        throw NetworkError(problem.empty() ? "This computer has no network." : problem);
    }
}

DatagramSockets::~DatagramSockets() {
    for (const std::intptr_t handle : handles_) {
        if (handle != kNoSocket) net::closeHandle(static_cast<net::Handle>(handle));
    }
}

std::vector<Address> DatagramSockets::localAddresses() const {
    std::vector<Address> result;
    const auto add = [&](Address address) {
        if (handles_[address.isV6] == kNoSocket) return;
        address.port = ports_[address.isV6];
        if (std::ranges::find(result, address) == result.end()) result.push_back(address);
    };
    for (const bool isV6 : {false, true}) {
        const auto address = internetAddress(isV6);
        if (address && !isLoopback(*address)) add(*address);
    }
#ifndef __MSDOS__
    // A computer can have more networks, for example a VPN. DOS has only one, and no computer name.
    char name[256] = "";
    if (gethostname(name, sizeof name - 1) == 0 && name[0] != '\0') {
        for (const Address& address : findAddresses({name, 9})) {
            if (!isLoopback(address)) add(address);
        }
    }
#endif
    if (result.empty()) {
        Address address;
        address.ip = {127, 0, 0, 1};
        add(address);
    }
    return result;
}

void DatagramSockets::send(const Address& to, ByteView packet) {
    const std::intptr_t handle = handles_[to.isV6];
    if (handle == kNoSocket) return;
    const net::Address address = toNet(to);
    static_cast<void>(sendto(static_cast<net::Handle>(handle), reinterpret_cast<const char*>(packet.data()),
                             static_cast<int>(packet.size()), 0, address.get(), static_cast<socklen_t>(address.length)));
}

std::optional<std::pair<Address, Bytes>> DatagramSockets::receive(std::chrono::milliseconds timeout) {
    for (bool waited = false;; waited = true) {
        std::vector<net::Handle> handles;
        for (const std::intptr_t handle : handles_) {
            if (handle == kNoSocket) continue;
            handles.push_back(static_cast<net::Handle>(handle));
            net::Address from;
            socklen_t length = sizeof from.storage;
            Bytes packet(kMaxDatagram);
            const auto got = recvfrom(handles.back(), reinterpret_cast<char*>(packet.data()), static_cast<int>(packet.size()),
                                      0, reinterpret_cast<sockaddr*>(&from.storage), &length);
            // An error can be the answer to an earlier packet, for a computer that has no such port.
            const auto sender = got >= 0 ? fromNet(from) : std::nullopt;
            if (!sender) continue;
            packet.resize(static_cast<std::size_t>(got));
            return std::pair(*sender, std::move(packet));
        }
        if (waited || timeout <= std::chrono::milliseconds(0)) return std::nullopt;
        net::wait(handles, net::Event::Readable, timeout);
    }
}

void DatagramSockets::wake() {
    Address own;
    own.isV6 = handles_[0] == kNoSocket;
    own.port = ports_[own.isV6];
    if (own.isV6) own.ip[15] = 1;
    else own.ip = {127, 0, 0, 1};
    send(own, {});
}

}  // namespace solidvnc::p2p
