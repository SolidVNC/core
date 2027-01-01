// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The messages between a computer and the gateway. Each one is a line
// of ASCII words. docs/gateway.md lists them.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "solidvnc/base/stream.h"
#include "solidvnc/p2p/direct_connection.h"

namespace solidvnc::p2p {

inline constexpr std::string_view kGatewayVersion = "1";
inline constexpr std::string_view kNoWord = "-";  ///< A word for an empty value.

/** The words of a message. There is a minimum of one. */
using GatewayMessage = std::vector<std::string>;

/** Reads the messages from a stream. */
class GatewayReader {
public:
    static constexpr std::size_t kMaxLine = 8192;

    /**
     * Make a reader.
     * @param in  The source. It must exist longer than the reader.
     */
    explicit GatewayReader(InputStream& in) : in_(in) {}

    /**
     * Wait for a message.
     * @return The message, or nothing at the end of the stream.
     * @throws ProtocolError  The line is too long, is empty or has incorrect characters.
     */
    std::optional<GatewayMessage> next();

private:
    InputStream& in_;
    std::string buffer_;
};

/**
 * Write a message.
 * @param out      The destination.
 * @param message  The words. They must not be empty or contain spaces.
 */
void writeGatewayMessage(OutputStream& out, const GatewayMessage& message);

/**
 * Add the servers of a SERVERS message to the settings. Unknown kinds of servers are not used.
 * @param message  The message.
 * @param gateway  The host of the gateway, for the servers that it has itself.
 * @param options  The settings.
 * @throws ProtocolError  The message is not correct.
 */
void addServers(const GatewayMessage& message, const std::string& gateway, DirectOptions& options);

/**
 * Throw the error for an ERROR message.
 * @param message  The message.
 */
[[noreturn]] void throwGatewayError(const GatewayMessage& message);

}  // namespace solidvnc::p2p
