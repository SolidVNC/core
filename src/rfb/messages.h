// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The parts of the messages that the client and the server share.
#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

namespace solidvnc::rfb {

/** The longest name of a desktop and the longest reason text, in bytes. */
inline constexpr std::uint32_t kMaxText = 64 * 1024;

/** The longest side of a mouse pointer. */
inline constexpr int kMaxCursorSide = 1024;

/** The numbers of the security types. Those above 255 are VeNCrypt subtypes. */
enum SecurityType : std::uint32_t {
    kNoneType = 1,
    kVncPasswordType = 2,
    kVeNCryptType = 19,
    kPlainType = 256,
    kTlsNone = 257,
    kTlsVnc = 258,
    kTlsPlain = 259,
    kX509None = 260,
    kX509Vnc = 261,
    kX509Plain = 262,
    kX509Solid = 0x535A0003,  ///< The sign-in between two SolidVNC computers.
};

/** The numbers of the messages from the client. */
enum ClientMessage : std::uint8_t {
    kSetPixelFormat = 0,
    kSetEncodings = 2,
    kUpdateRequest = 3,
    kKeyEvent = 4,
    kPointerEvent = 5,
    kClientCutText = 6,
    kSetDesktopSize = 251,
};

/** The numbers of the messages from the server. */
enum ServerMessage : std::uint8_t {
    kUpdate = 0,
    kColorMap = 1,
    kBell = 2,
    kServerCutText = 3,
};

/** The message of the channel between two SolidVNC computers, in the two directions. */
inline constexpr std::uint8_t kPeerMessage = 0x53;

/**
 * Read a big-endian number.
 * @param data  The bytes of the number, 1 to 8.
 */
inline std::uint64_t readNumber(std::span<const std::uint8_t> data) {
    std::uint64_t value = 0;
    for (const std::uint8_t byte : data) value = value << 8 | byte;
    return value;
}

/**
 * Limit a position or a length to the values that the protocol can send.
 * @param value  The position or the length.
 */
inline std::uint16_t clampToU16(int value) {
    return static_cast<std::uint16_t>(std::clamp(value, 0, 0xFFFF));
}

}  // namespace solidvnc::rfb
