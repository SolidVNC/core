// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/ica.md gives the packet format and its sources.
#include "solidvnc/ica/browser.h"

#include <algorithm>
#include <array>
#include <iterator>

#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"
#include "solidvnc/base/udp_socket.h"

namespace solidvnc::ica {
namespace {

constexpr std::size_t kLastPosition = 30;   ///< The position of the "last packet" byte.
constexpr std::size_t kMinLength = 36;      ///< The length of an answer without names.
constexpr std::size_t kNamesPosition = 40;  ///< The position of the first name.
constexpr int kMaxPackets = 256;            ///< A limit, because a server can be hostile.

/** The type of a request. */
enum class Request : std::uint8_t { Hello = 0x30, List = 0x32, PrepareApplications = 0x36 };

/**
 * Make a request.
 * @param type    The type.
 * @param length  The length of the packet, from 10 to 255.
 */
std::vector<std::uint8_t> makeRequest(Request type, std::uint8_t length) {
    // The function of bytes 4 to 7 is not known. Each known request has the same values.
    const std::array<std::uint8_t, 8> start{
        length, 0, 1, static_cast<std::uint8_t>(type), 0x02, 0xFD, 0xA8, 0xE3};
    std::vector<std::uint8_t> packet(length);
    std::copy(start.begin(), start.end(), packet.begin());
    return packet;
}

/**
 * Make the request for a list.
 * @param list  The list.
 */
std::vector<std::uint8_t> makeListRequest(BrowserList list) {
    std::vector<std::uint8_t> packet = makeRequest(Request::List, 42);
    packet[28] = list == BrowserList::Servers ? 0x01 : 0x21;
    packet[30] = 0x02;
    return packet;
}

}  // namespace

BrowserAnswer parseBrowserAnswer(std::span<const std::uint8_t> packet) {
    const std::size_t length = packet.size() < 2 ? 0 : packet[0] | packet[1] << 8;
    if (length < kMinLength || length > packet.size()) {
        throw ProtocolError("The Citrix server sent a list that is not correct.");
    }
    BrowserAnswer answer;
    answer.last = packet[kLastPosition] == 1;
    const auto end = packet.begin() + static_cast<std::ptrdiff_t>(length);
    const auto names = static_cast<std::ptrdiff_t>(std::min(length, kNamesPosition));
    for (auto start = packet.begin() + names; start < end;) {
        const auto zero = std::find(start, end, std::uint8_t{0});
        // The character set is not known. Latin-1 is correct for English names.
        if (zero != start) answer.names.push_back(latin1ToUtf8(std::string(start, zero)));
        if (zero == end) break;
        start = zero + 1;
    }
    return answer;
}

std::vector<std::string> browse(const Endpoint& server, BrowserList list,
                                std::chrono::milliseconds timeout) {
    UdpSocket socket(server);
    socket.send(makeRequest(Request::Hello, 30));
    socket.receive(timeout);
    if (list == BrowserList::Applications) {
        socket.send(makeRequest(Request::PrepareApplications, 32));
        socket.receive(timeout);
    }
    socket.send(makeListRequest(list));

    std::vector<std::string> names;
    for (int i = 0; i < kMaxPackets; ++i) {
        BrowserAnswer answer = parseBrowserAnswer(socket.receive(timeout));
        std::move(answer.names.begin(), answer.names.end(), std::back_inserter(names));
        if (answer.last) return names;
    }
    throw LimitError("The Citrix server sent a list that is too long.");
}

}  // namespace solidvnc::ica
