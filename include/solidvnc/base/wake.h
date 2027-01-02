// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace solidvnc {

/**
 * A network card that can start its computer. A server tells its cards to the
 * clients, and a client uses them when the computer sleeps or is off.
 */
struct NetworkCard {
    std::array<std::uint8_t, 6> address{};                       ///< The hardware address.
    std::array<std::uint8_t, 4> broadcast{255, 255, 255, 255};  ///< The IPv4 address of all computers in its network.

    bool operator==(const NetworkCard&) const = default;
};

/** The maximum number of cards in a list. */
inline constexpr std::size_t kMaxNetworkCards = 8;

/** The usual port for the packets. No program uses it, because the card itself reads them. */
inline constexpr std::uint16_t kWakePort = 9;

/**
 * Write a card as text for a settings file, for example "00-1A-2B-3C-4D-5E 192.168.1.255".
 * @param card  The card.
 */
std::string formatNetworkCard(const NetworkCard& card);

/**
 * Read the text of a card.
 * @param text  The hardware address with "-" or ":", and then the broadcast
 *              address. Without the second address, it is 255.255.255.255.
 * @return The card, or nothing if the text is not correct.
 */
std::optional<NetworkCard> parseNetworkCard(std::string_view text);

/**
 * Make the "magic packet" that starts a computer.
 * @param address  The hardware address of its card.
 */
std::array<std::uint8_t, 102> makeWakePacket(const std::array<std::uint8_t, 6>& address);

/**
 * Start a computer that sleeps or is off. Each card gets a packet through its
 * own network and through all networks of this computer. There is no answer. A
 * computer needs some seconds or minutes until a client can connect.
 * @param cards  The network cards of the computer. Only the first kMaxNetworkCards are used.
 * @param port   The port for the packets.
 * @throws NetworkError  The system sent no packet, or the list is empty.
 */
void wakeComputer(std::span<const NetworkCard> cards, std::uint16_t port = kWakePort);

}  // namespace solidvnc
