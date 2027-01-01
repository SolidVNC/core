// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <string>

#include "solidvnc/base/geometry.h"

namespace solidvnc::rdp {

/** The usual TCP port of an RDP server. */
inline constexpr std::uint16_t kDefaultPort = 3389;

/** The settings of an RDP client session. */
struct ClientOptions {
    /** The size of the remote screen at the start. */
    Size desktopSize{1024, 768};

    /** The number of bits for the color of a pixel: 8, 15, 16, 24 or 32. */
    int colorBits = 32;

    /** The name of this computer. A server can show it, and can use it to count licenses. */
    std::string clientName = "SolidVNC";

    /**
     * The smallest encryption key to accept, in bits. 256 is the setting
     * "Require 256-bit encryption". All RDP connections have encryption and
     * a certificate, thus each smaller value operates as 128.
     */
    int minimumKeyBits = 128;

    /**
     * Play the sound here, with SessionListener::onSound(). If this is false,
     * the server does not send its sound.
     */
    bool sound = false;

    /** The maximum number of pixels of the remote picture. */
    std::uint64_t maxPixels = 64ULL * 1024 * 1024;

    /** The maximum length of clipboard text from the server, in bytes of UTF-16 text. */
    std::uint32_t maxClipboard = 1024 * 1024;
};

}  // namespace solidvnc::rdp
