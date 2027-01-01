// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>

#include "solidvnc/base/stream.h"

namespace solidvnc::ica {

constexpr std::uint16_t kPort = 1494;

/** An ICA server sends these bytes again and again until the client sends them too. */
constexpr std::array<std::uint8_t, 6> kGreeting{0x7F, 0x7F, 'I', 'C', 'A', 0};

/** The maximum length of one buffer that a server or a client sends. */
constexpr std::uint16_t kMaxBuffer = 1460;

/**
 * The priority of a buffer. The lowest number is the most important. Servers
 * before MetaFrame 1.8 Feature Release 1 always use High.
 */
enum class Priority : std::uint8_t { High = 0, Medium = 1, Low = 2, Background = 3 };

/** The header before each buffer: a length of 14 bits and a priority of 2 bits. */
struct BufferHeader {
    std::uint16_t length = 0;
    Priority priority = Priority::High;

    bool operator==(const BufferHeader&) const = default;
};

/**
 * Make the two bytes of a header.
 * @param header  The values.
 * @throws std::invalid_argument  The length is more than kMaxBuffer.
 */
std::array<std::uint8_t, 2> encodeHeader(const BufferHeader& header);

/**
 * Read the two bytes of a header.
 * @param bytes  The bytes.
 * @throws ProtocolError  The length is more than kMaxBuffer.
 */
BufferHeader decodeHeader(const std::array<std::uint8_t, 2>& bytes);

/**
 * Read the first bytes of a connection, and tell if they are from an ICA
 * server. Such a server speaks first. This call waits for the data, thus a
 * different thread must stop the stream if the server sends nothing.
 * @param stream  The new connection.
 */
bool readGreeting(InputStream& stream);

}  // namespace solidvnc::ica
