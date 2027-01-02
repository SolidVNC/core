// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "mcs.h"

#include <algorithm>
#include <initializer_list>

#include "der.h"

namespace solidvnc::rdp {
namespace {

constexpr std::uint16_t kFirstUser = 1001;  ///< The protocol sends user numbers minus this value.
constexpr std::size_t kChannelName = 8;     ///< The size of the name of a virtual channel.
constexpr std::uint8_t kJoinAnswerHasChannel = 2;

/** The types of the messages. The low 2 bits tell which optional parts are there. */
enum class McsType : std::uint8_t {
    ErectDomain = 1,
    Disconnect = 8,
    AttachUserRequest = 10,
    AttachUserConfirm = 11,
    JoinRequest = 14,
    JoinConfirm = 15,
    SendDataRequest = 25,
    SendDataIndication = 26,
};

/** The blocks with the values of the two computers (MS-RDPBCGR 2.2.1.3). */
enum class Block : std::uint16_t {
    ClientCore = 0xC001,
    ClientSecurity = 0xC002,
    ClientNetwork = 0xC003,
    ClientCluster = 0xC004,
    ServerSecurity = 0x0C02,
    ServerNetwork = 0x0C03,
};

/** Get the first byte of a message. */
constexpr std::uint8_t firstByte(McsType type) {
    return static_cast<std::uint8_t>(static_cast<int>(type) << 2);
}

/**
 * Start to read a message, and examine its type.
 * @param data  The message.
 * @param type  The type that it must have.
 * @param flags Receives the low 2 bits.
 */
PduReader openMessage(ByteView data, McsType type, int& flags) {
    PduReader in(data);
    const std::uint8_t first = in.u8();
    flags = first & 3;
    if (first >> 2 == static_cast<int>(McsType::Disconnect)) {
        throw ServerClosedError("The server closed the connection.");
    }
    if (first >> 2 != static_cast<int>(type)) {
        throw ProtocolError("The RDP server sent a message at an incorrect time.");
    }
    return in;
}

/**
 * Read a length that has one or two bytes.
 * @param in  The message.
 */
std::size_t readLength(PduReader& in) {
    const std::size_t first = in.u8();
    return first & 0x80 ? (first & 0x7F) << 8 | in.u8() : first;
}

/**
 * Add a length with two bytes.
 * @param out     The message.
 * @param length  The length.
 */
void addLength(PduWriter& out, std::size_t length) {
    if (length >= 0x4000) throw LimitError("A message for the RDP server is too long.");
    out.u16(static_cast<std::uint16_t>(0x8000 | length));
}

/**
 * Make the limits of the connection.
 * @param values  The values in the sequence of T.125.
 */
Bytes makeLimits(std::initializer_list<std::uint32_t> values) {
    Bytes items;
    for (const std::uint32_t value : values) {
        const Bytes item = derInteger(value);
        items.insert(items.end(), item.begin(), item.end());
    }
    return derItem(DerTag::Sequence, {items});
}

/**
 * Add a block.
 * @param out       The destination.
 * @param type      The type.
 * @param contents  The contents.
 */
void addBlock(PduWriter& out, Block type, const PduWriter& contents) {
    out.le16(static_cast<std::uint32_t>(type));
    out.le16(static_cast<std::uint32_t>(contents.size() + 4)).add(contents.data());
}

/**
 * Make the blocks of the client.
 * @param client  The values of this client.
 */
PduWriter describeClient(const ClientDescription& client) {
    constexpr std::uint32_t kOldColors = 0xCA01;  ///< 8 bits. The later fields replace this value.
    constexpr std::uint32_t kUsKeyboard = 0x0409;
    constexpr std::uint32_t kAllColors = 0x0F;    ///< 24, 16, 15 and 32 bits.
    constexpr std::uint32_t kErrorInfo = 1;       ///< The server tells why it stops.
    constexpr std::uint32_t k32Bits = 2;
    constexpr std::uint32_t kGraphics = 0x100;
    PduWriter core;
    core.le32(0x00080004);  // The version: RDP 5 and later.
    core.le16(static_cast<std::uint32_t>(client.desktopSize.width));
    core.le16(static_cast<std::uint32_t>(client.desktopSize.height));
    core.le16(kOldColors).le16(0xAA03).le32(kUsKeyboard).le32(2600);
    core.field(toUtf16(client.name), 32);
    core.le32(4).le32(0).le32(12).zeros(64);  // A keyboard with 12 function keys.
    core.le16(kOldColors).le16(1).le32(0);
    core.le16(static_cast<std::uint32_t>(client.colorBits == 32 ? 24 : client.colorBits));
    core.le16(kAllColors).le16(kErrorInfo | (client.colorBits == 32 ? k32Bits : 0) |
                               (client.graphics ? kGraphics : 0));
    core.zeros(64).zeros(2).le32(client.protocol);

    PduWriter cluster;
    // The server can tell the client to use a different computer.
    constexpr std::uint32_t kCanRedirect = 0x0D;
    constexpr std::uint32_t kHasSession = 2;
    cluster.le32(kCanRedirect | (client.earlierSession != 0 ? kHasSession : 0));
    cluster.le32(client.earlierSession);
    PduWriter security;
    security.zeros(8);  // TLS does the encryption.
    PduWriter network;
    network.le32(static_cast<std::uint32_t>(client.channels.size()));
    for (const auto& [name, showsFlags] : client.channels) {
        constexpr std::uint32_t kReady = 0xC0000000;  // With the encryption of the session.
        constexpr std::uint32_t kShowFlags = 0x00200000;
        network.text(name).pad(kChannelName - name.size());
        network.le32(kReady | (showsFlags ? kShowFlags : 0));
    }

    PduWriter blocks;
    addBlock(blocks, Block::ClientCore, core);
    addBlock(blocks, Block::ClientCluster, cluster);
    addBlock(blocks, Block::ClientSecurity, security);
    addBlock(blocks, Block::ClientNetwork, network);
    return blocks;
}

/** The start of the two messages of T.124: the name of the standard. */
constexpr std::uint8_t kConferenceKey[] = {0, 5, 0, 0x14, 0x7C, 0, 1};

}  // namespace

Bytes makeConnectInitial(const ClientDescription& client) {
    const PduWriter blocks = describeClient(client);
    // The request for a conference (T.124). Only the lengths are variable.
    PduWriter request;
    request.add({0, 8, 0, 0x10, 0, 1, 0xC0, 0}).text("Duca");
    addLength(request, blocks.size());
    request.add(blocks.data());
    PduWriter conference;
    conference.add(kConferenceKey);
    addLength(conference, request.size());
    conference.add(request.data());

    const std::uint8_t domain[] = {1};
    const std::uint8_t yes[] = {0xFF};
    return derItem(DerTag::ConnectInitial,
                   {derItem(DerTag::OctetString, {domain}), derItem(DerTag::OctetString, {domain}),
                    derItem(DerTag::Boolean, {yes}),
                    makeLimits({34, 2, 0, 1, 0, 1, 0xFFFF, 2}),
                    makeLimits({1, 1, 1, 1, 0, 1, 0x420, 2}),
                    makeLimits({0xFFFF, 0xFC17, 0xFFFF, 1, 0, 1, 0xFFFF, 2}),
                    derItem(DerTag::OctetString, {conference.data()})});
}

Channels readConnectResponse(ByteView data, std::size_t count) {
    PduReader in(data);
    PduReader items = readDer(in, DerTag::ConnectResponse);
    if (readDerNumber(items, DerTag::Enumerated) != 0) {
        throw RefusedError("The RDP server refused the session.");
    }
    static_cast<void>(readDerNumber(items));
    static_cast<void>(readDer(items, DerTag::Sequence));
    PduReader conference = readDer(items, DerTag::OctetString);
    conference.skip(sizeof kConferenceKey);
    static_cast<void>(readLength(conference));
    // The type, the node, the tag with its length, the result, and the key "McDn".
    conference.skip(3);
    conference.skip(conference.u8());
    conference.skip(3);
    conference.skip(1 + 4);
    PduReader blocks = conference.part(readLength(conference));

    Channels channels;
    channels.others.resize(count);
    while (blocks.left() >= 4) {
        const auto type = static_cast<Block>(blocks.u16());
        const std::size_t size = blocks.u16();
        if (size < 4) throw ProtocolError("The description of the RDP server is not correct.");
        PduReader block = blocks.part(size - 4);
        if (type == Block::ServerNetwork) {
            channels.session = block.u16();
            const std::size_t given = block.u16();
            for (std::size_t i = 0; i < std::min(count, given); ++i) channels.others[i] = block.u16();
        }
        if (type == Block::ServerSecurity && block.u32() != 0) {
            throw ProtocolError("The RDP server wants a second encryption.");
        }
    }
    if (channels.session == 0) throw ProtocolError("The RDP server gave no channel.");
    return channels;
}

Bytes makeErectDomain() { return {firstByte(McsType::ErectDomain), 1, 0, 1, 0}; }

Bytes makeAttachUser() { return {firstByte(McsType::AttachUserRequest)}; }

std::uint16_t readAttachUser(ByteView data) {
    int flags = 0;
    PduReader in = openMessage(data, McsType::AttachUserConfirm, flags);
    if (in.u8() != 0) throw RefusedError("The RDP server refused the session.");
    return static_cast<std::uint16_t>(in.big16() + kFirstUser);
}

Bytes makeJoin(std::uint16_t user, std::uint16_t channel) {
    PduWriter out;
    out.u8(firstByte(McsType::JoinRequest));
    out.u16(static_cast<std::uint16_t>(user - kFirstUser)).u16(channel);
    return {out.data().begin(), out.data().end()};
}

void checkJoin(ByteView data, std::uint16_t channel) {
    int flags = 0;
    PduReader in = openMessage(data, McsType::JoinConfirm, flags);
    const bool accepted = in.u8() == 0;
    in.skip(4);
    if (!accepted || ((flags & kJoinAnswerHasChannel) != 0 && in.big16() != channel)) {
        throw RefusedError("The RDP server refused a channel.");
    }
}

Bytes makeChannelData(std::uint16_t user, std::uint16_t channel, ByteView data) {
    constexpr std::uint8_t kHighPriority = 0x70;  ///< And the data is not divided.
    PduWriter out;
    out.u8(firstByte(McsType::SendDataRequest));
    out.u16(static_cast<std::uint16_t>(user - kFirstUser)).u16(channel).u8(kHighPriority);
    addLength(out, data.size());
    out.add(data);
    return {out.data().begin(), out.data().end()};
}

ChannelData readChannelData(ByteView data) {
    if (!data.empty() && data[0] >> 2 == static_cast<int>(McsType::Disconnect)) return {};
    int flags = 0;
    PduReader in = openMessage(data, McsType::SendDataIndication, flags);
    in.skip(2);
    const std::uint16_t channel = in.big16();
    in.skip(1);
    return {channel, in.take(readLength(in))};
}

}  // namespace solidvnc::rdp
