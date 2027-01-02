// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The messages that the client sends on the channel of the session. The
// specification is MS-RDPBCGR.
#pragma once

#include <cstdint>
#include <vector>

#include "../input.h"
#include "account.h"
#include "pdu.h"
#include "solidvnc/base/session.h"

namespace solidvnc::rdp {

/** The types of the control messages (MS-RDPBCGR 2.2.8.1.1.1.1). */
enum class ShareType : std::uint8_t {
    DemandActive = 1,
    ConfirmActive = 3,
    DeactivateAll = 6,
    Data = 7,
    Redirect = 10,
};

/** The types of the data messages (MS-RDPBCGR 2.2.8.1.1.1.2). */
enum class ShareDataType : std::uint8_t {
    Update = 2,
    Control = 20,
    Pointer = 27,
    Synchronize = 31,
    PlaySound = 34,
    FontList = 39,
    FontMap = 40,
    ErrorInfo = 47,
};

/** The number of mouse pointers that the client keeps for the server. */
inline constexpr std::uint16_t kPointerCacheSize = 32;

/** The largest picture message that the client joins from its parts, in bytes. */
inline constexpr std::uint32_t kMaxUpdate = 1024 * 1024;

/**
 * Make the message with the credentials and the settings of the user.
 * @param account  The account.
 * @param sound    True if the client plays the sound.
 */
Bytes makeClientInfo(const Account& account, bool sound);

/** The functions of the two computers for one period of the session. */
struct ShareSettings {
    std::uint32_t shareId = 0;
    std::uint16_t user = 0;
    Size desktopSize;
    int colorBits = 0;
};

/**
 * Make the message that accepts the settings of the server.
 * @param settings  The settings.
 */
Bytes makeConfirmActive(const ShareSettings& settings);

/**
 * Make the messages that start the input and the output.
 * @param settings  The settings.
 */
std::vector<Bytes> makeStart(const ShareSettings& settings);

/**
 * Make the packet for some keys.
 * @param events  The keys, with a maximum of 4.
 */
Bytes makeKeyPacket(const std::vector<KeyEvent>& events);

/**
 * Make the packet for some mouse events.
 * @param events  The events, with a maximum of 15.
 */
Bytes makeMousePacket(const std::vector<MouseEvent>& events);

/** Make the packet that sets Num Lock on and releases the other locks. */
Bytes makeLockPacket();

}  // namespace solidvnc::rdp
