// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The Multipoint Communication Service (T.125). It gives each message a channel.
// RDP uses only a small and fixed part of it.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "pdu.h"
#include "solidvnc/rdp/options.h"

namespace solidvnc::rdp {

/** A virtual channel that the client asks for. */
struct ChannelRequest {
    std::string_view name;    ///< A maximum of 7 characters.
    bool showsFlags = false;  ///< The program of the server gets the flags of each part.
};

/** The values that the client tells the server at the start. */
struct ClientDescription {
    Size desktopSize;
    int colorBits = 32;
    bool graphics = false;       ///< The client has the graphics pipeline.
    std::uint32_t protocol = 0;  ///< The security method that the server selected.
    std::string name;            ///< The name of this computer.
    std::uint32_t earlierSession = 0;  ///< The session of the user on this server, or 0.
    std::vector<ChannelRequest> channels;  ///< The virtual channels.
};

/** The channels that the server gives to the client. */
struct Channels {
    std::uint16_t session = 0;
    /** The virtual channels, in the sequence of ClientDescription::channels. 0 is a refused one. */
    std::vector<std::uint16_t> others;
};

/**
 * Make the first message of the session.
 * @param client  The values of this client.
 */
Bytes makeConnectInitial(const ClientDescription& client);

/**
 * Read the answer to the first message.
 * @param data   The message of the server.
 * @param count  The number of virtual channels that the client asked for.
 */
Channels readConnectResponse(ByteView data, std::size_t count);

/** Make the message that selects the domain. It has no answer. */
Bytes makeErectDomain();

/** Make the message that asks for a user number. */
Bytes makeAttachUser();

/**
 * Read the answer to makeAttachUser().
 * @param data  The message of the server.
 * @return The user number.
 */
std::uint16_t readAttachUser(ByteView data);

/**
 * Make the message to join a channel.
 * @param user     The user number.
 * @param channel  The channel.
 */
Bytes makeJoin(std::uint16_t user, std::uint16_t channel);

/**
 * Examine the answer to makeJoin().
 * @param data     The message of the server.
 * @param channel  The channel.
 */
void checkJoin(ByteView data, std::uint16_t channel);

/**
 * Put data in a message for a channel.
 * @param user     The user number.
 * @param channel  The channel.
 * @param data     The data, with less than 16 KB.
 */
Bytes makeChannelData(std::uint16_t user, std::uint16_t channel, ByteView data);

/** Data from a channel. */
struct ChannelData {
    std::uint16_t channel = 0;  ///< The channel, or 0 if the server ends the session.
    ByteView data;
};

/**
 * Read a message of the session.
 * @param data  The message of the server.
 */
ChannelData readChannelData(ByteView data);

}  // namespace solidvnc::rdp
