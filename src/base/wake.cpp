// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/wake.h"

#include <algorithm>
#include <charconv>
#include <cstring>

#include "socket.h"
#include "solidvnc/base/error.h"

#ifndef _WIN32
#include <netinet/in.h>
#endif
// Old systems and old versions of Android do not have this function.
#if __has_include(<ifaddrs.h>) && !(defined(__ANDROID__) && __ANDROID_API__ < 24)
#include <ifaddrs.h>
#include <net/if.h>
#define SOLIDVNC_HAS_IFADDRS 1
#endif

namespace solidvnc {

using namespace net;

namespace {

using Ipv4 = std::array<std::uint8_t, 4>;

/** The way of a packet. */
struct Route {
    Ipv4 from;  ///< The address of this computer, or zeros if the system selects it.
    Ipv4 to;

    bool operator==(const Route&) const = default;
};

#if defined(_WIN32) || defined(SOLIDVNC_HAS_IFADDRS)
/**
 * Get the IPv4 address in an address of the system.
 * @param address  The address, with the type AF_INET.
 */
Ipv4 ipv4Of(const void* address) {
    sockaddr_in value;
    std::memcpy(&value, address, sizeof value);
    Ipv4 result;
    std::memcpy(result.data(), &value.sin_addr, result.size());
    return result;
}
#endif

/**
 * Make an address for the socket functions.
 * @param ip    The IPv4 address.
 * @param port  The port.
 */
sockaddr_in socketAddress(const Ipv4& ip, std::uint16_t port) {
    sockaddr_in result{};
    result.sin_family = AF_INET;
    result.sin_port = htons(port);
    std::memcpy(&result.sin_addr, ip.data(), ip.size());
    return result;
}

/** Get a route to all computers in each network of this computer. */
std::vector<Route> localRoutes() {
    // The system usually sends this one only through one network card.
    std::vector<Route> routes{{{}, NetworkCard().broadcast}};
#if defined(_WIN32)
    // Windows selects the network card with the local address.
    char name[256] = "";
    if (gethostname(name, sizeof name - 1) != 0) return routes;
    for (const Address& address : resolve({name, 0})) {
        if (address.storage.ss_family == AF_INET) routes.push_back({ipv4Of(&address.storage), NetworkCard().broadcast});
    }
#elif defined(SOLIDVNC_HAS_IFADDRS)
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return routes;
    for (const ifaddrs* item = list; item; item = item->ifa_next) {
        if (!item->ifa_addr || item->ifa_addr->sa_family != AF_INET || !item->ifa_broadaddr) continue;
        if ((item->ifa_flags & IFF_UP) != 0 && (item->ifa_flags & IFF_BROADCAST) != 0) {
            routes.push_back({{}, ipv4Of(item->ifa_broadaddr)});
        }
    }
    freeifaddrs(list);
#endif
    return routes;
}

/**
 * Send one packet.
 * @param route   The way.
 * @param port    The port of the other computers.
 * @param packet  The data.
 * @return 0, or the error of the system.
 */
int sendBroadcast(const Route& route, std::uint16_t port, std::span<const std::uint8_t> packet) {
    const SocketOwner socket(::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    const sockaddr_in from = socketAddress(route.from, 0);
    const sockaddr_in to = socketAddress(route.to, port);
    if (socket.get() == INVALID_SOCKET || !enable(socket.get(), SOL_SOCKET, SO_BROADCAST) ||
        bind(socket.get(), reinterpret_cast<const sockaddr*>(&from), sizeof from) != 0 ||
        sendto(socket.get(), reinterpret_cast<const char*>(packet.data()), static_cast<int>(packet.size()), 0,
               reinterpret_cast<const sockaddr*>(&to), sizeof to) < 0) {
        return lastError();
    }
    return 0;
}

/**
 * Read numbers with a character between them.
 * @param text       The text. The function removes the part that it read.
 * @param numbers    Gets the numbers.
 * @param separator  The character.
 * @param base       10, or 16 for numbers with two digits.
 * @return False if the text is not correct.
 */
bool readNumbers(std::string_view& text, std::span<std::uint8_t> numbers, char separator, int base) {
    for (std::size_t i = 0; i < numbers.size(); ++i) {
        if (i > 0) {
            if (text.empty() || text.front() != separator) return false;
            text.remove_prefix(1);
        }
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), numbers[i], base);
        const auto length = static_cast<std::size_t>(end - text.data());
        if (error != std::errc() || (base == 16 && length != 2)) return false;
        text.remove_prefix(length);
    }
    return true;
}

/**
 * Write an IPv4 address.
 * @param address  The address.
 */
std::string formatIpv4(const Ipv4& address) {
    std::string text;
    for (const std::uint8_t part : address) text += (text.empty() ? "" : ".") + std::to_string(part);
    return text;
}

}  // namespace

std::string formatNetworkCard(const NetworkCard& card) {
    constexpr std::string_view kDigits = "0123456789ABCDEF";
    std::string text;
    for (const std::uint8_t part : card.address) {
        if (!text.empty()) text += '-';
        text += kDigits[part >> 4];
        text += kDigits[part & 0xF];
    }
    return text + ' ' + formatIpv4(card.broadcast);
}

std::optional<NetworkCard> parseNetworkCard(std::string_view text) {
    NetworkCard card;
    const char separator = text.size() > 2 && text[2] == ':' ? ':' : '-';
    if (!readNumbers(text, card.address, separator, 16)) return std::nullopt;
    if (text.empty()) return card;
    if (text.front() != ' ') return std::nullopt;
    text.remove_prefix(1);
    if (!readNumbers(text, card.broadcast, '.', 10) || !text.empty()) return std::nullopt;
    return card;
}

std::array<std::uint8_t, 102> makeWakePacket(const std::array<std::uint8_t, 6>& address) {
    std::array<std::uint8_t, 102> packet;
    auto position = std::fill_n(packet.begin(), 6, std::uint8_t{0xFF});
    while (position != packet.end()) position = std::ranges::copy(address, position).out;
    return packet;
}

void wakeComputer(std::span<const NetworkCard> cards, std::uint16_t port) {
    start();
    const std::vector<Route> local = localRoutes();
    int error = 0;
    bool sent = false;
    for (const NetworkCard& card : cards.first(std::min(cards.size(), kMaxNetworkCards))) {
        std::vector<Route> routes = local;
        // A router sends this packet only to the network of the card.
        const Route remote{{}, card.broadcast};
        if (std::ranges::find(routes, remote) == routes.end()) routes.push_back(remote);
        for (const Route& route : routes) {
            const int result = sendBroadcast(route, port, makeWakePacket(card.address));
            if (result == 0) sent = true;
            else error = result;
        }
    }
    if (!sent) {
        throw NetworkError(cards.empty() ? "The network cards of the computer are not known."
                                         : "Cannot send the packet that starts the computer: " + errorText(error));
    }
}

}  // namespace solidvnc
