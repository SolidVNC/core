// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace solidvnc {

/** The address of a server. */
struct Endpoint {
    std::string host;
    std::uint16_t port = 0;

    bool operator==(const Endpoint&) const = default;
};

/**
 * Read an address in the usual VNC form.
 *
 * The forms are "host", "host:display", "host:port" and "host::port". A
 * number from 0 to 99 after one colon is a display. Put an IPv6 address
 * in brackets, for example "[fe80::1]:1". Without brackets, "fe80::1" is
 * port 1 of the host "fe80".
 *
 * @param text      The address. An empty host is the local computer.
 * @param basePort  The port of display 0.
 * @return The address.
 * @throws std::invalid_argument  The text is not a correct address.
 */
Endpoint parseEndpoint(std::string_view text, std::uint16_t basePort = 5900);

}  // namespace solidvnc
