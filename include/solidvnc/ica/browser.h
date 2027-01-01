// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "solidvnc/base/endpoint.h"

namespace solidvnc::ica {

/** The UDP port of the ICA Browser service, which old Citrix servers have. */
constexpr std::uint16_t kBrowserPort = 1604;

/** The lists that an ICA Browser service has. */
enum class BrowserList {
    Servers,       ///< The names of the Citrix servers.
    Applications,  ///< The names of the published applications.
};

/** The data of one answer packet. */
struct BrowserAnswer {
    std::vector<std::string> names;
    bool last = false;  ///< No more packets follow.
};

/**
 * Read one answer packet.
 * @param packet  The packet.
 * @throws ProtocolError  The packet is not correct.
 */
BrowserAnswer parseBrowserAnswer(std::span<const std::uint8_t> packet);

/**
 * Ask an old Citrix server for a list. The protocol has no encryption and
 * no sign-in, thus the names can come from an attacker.
 * @param server   The server.
 * @param list     The list.
 * @param timeout  The maximum time for each answer.
 * @return The names as UTF-8 text.
 * @throws TimeoutError   The server did not answer.
 * @throws NetworkError   The network connection failed.
 * @throws ProtocolError  An answer is not correct.
 * @throws LimitError     The list is too long.
 */
std::vector<std::string> browse(const Endpoint& server, BrowserList list,
                                std::chrono::milliseconds timeout = std::chrono::seconds(5));

}  // namespace solidvnc::ica
