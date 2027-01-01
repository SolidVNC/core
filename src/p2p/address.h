// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <span>
#include <vector>

namespace solidvnc::p2p {

using Bytes = std::vector<std::uint8_t>;
using ByteView = std::span<const std::uint8_t>;

/** A numeric network address with its port. */
struct Address {
    bool isV6 = false;
    std::array<std::uint8_t, 16> ip{};  ///< An IPv4 address uses only the first 4 bytes.
    std::uint16_t port = 0;
    std::uint8_t tunnel = 0;  ///< Not 0 for a server at the end of a TurnTunnel. The other members are then 0.

    auto operator<=>(const Address&) const = default;

    /** Get the bytes of the address without the port. */
    ByteView bytes() const { return std::span(ip).first(isV6 ? 16 : 4); }
};

}  // namespace solidvnc::p2p
