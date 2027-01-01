// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <string>
#include <vector>

#include "little_endian.h"
#include "solidvnc/base/geometry.h"

namespace solidvnc::ica {

/** What the client tells the server in the handshake. */
struct ClientDescription {
    std::string name;       ///< The name of the client computer, as Latin-1 text.
    Size screen;            ///< The size of the remote screen.
    int colors = 256;       ///< The number of colors: 16, 256, 1 << 15, or 1 << 24.
    std::size_t cache = 0;  ///< The memory for pictures, in bytes.
};

/** The two generations of servers. They want different records. */
enum class Generation {
    Classic,  ///< WinFrame.
    Modern,   ///< MetaFrame XP and all later servers.
};

/** The class of a module. */
enum class ModuleClass : std::uint8_t {
    Engine = 0,
    WinStation = 2,
    VirtualChannel = 3,
    Protocol = 4,
    Transport = 5,
};

/** The positions of the values in the record of a module. */
constexpr std::size_t kModuleIndex = 2;
constexpr std::size_t kModuleClass = 3;

/**
 * Make the records of the modules. The server uses them to select its own
 * modules for the connection.
 * @param client      The values of this client.
 * @param generation  The generation of the server.
 * @return The records, in the sequence for the server. The last one has index 0.
 */
std::vector<Bytes> describeModules(const ClientDescription& client, Generation generation);

}  // namespace solidvnc::ica
