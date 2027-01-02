// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "dynamic_channels.h"

#include <algorithm>

namespace solidvnc::rdp {
namespace {

/** The largest message of the virtual channel. It is a part of a message of a dynamic channel. */
constexpr std::size_t kMaxPart = 128 * 1024;

/** The largest message that the client sends. It fits in one part. */
constexpr std::size_t kMaxSend = 1024;

/**
 * Read a number. Two bits tell its size.
 * @param in    The message.
 * @param bits  0 for one byte, 1 for two bytes, and 2 for four bytes.
 */
std::uint32_t readNumber(PduReader& in, int bits) {
    switch (bits & 3) {
        case 0: return in.u8();
        case 1: return in.u16();
        default: return in.u32();
    }
}

}  // namespace

/** The types of the messages (MS-RDPEDYC 2.2). */
enum class DynamicChannels::Command : std::uint8_t {
    Create = 1,
    FirstData = 2,
    Data = 3,
    Close = 4,
    Functions = 5,
};

DynamicChannel::DynamicChannel(DynamicChannels& channels, std::string_view name,
                               std::size_t maxMessage)
    : channels_(channels), name_(name), maxMessage_(maxMessage) {
    channels.known_.push_back(this);
}

void DynamicChannel::send(ByteView message) {
    if (message.size() > kMaxSend) throw LimitError("A message for the RDP server is too long.");
    channels_.sendCommand(DynamicChannels::Command::Data, id_, message);
}

DynamicChannels::DynamicChannels(Transport& transport)
    : VirtualChannel(transport, "drdynvc", kMaxPart) {}

void DynamicChannels::useMessage(PduReader in) {
    const int header = in.u8();
    const auto command = static_cast<Command>(header >> 4);
    if (command == Command::Functions) {
        // Version 3 adds only compression. Version 2 adds priorities, which change nothing here.
        constexpr std::uint16_t kVersion = 2;
        in.skip(1);
        const std::uint16_t version = std::min(in.u16(), kVersion);
        return send(PduWriter().add({static_cast<std::uint8_t>(header), 0}).le16(version).data());
    }
    const std::uint32_t id = readNumber(in, header);
    switch (command) {
        case Command::Create: create(id, in); break;
        case Command::FirstData: {
            const std::size_t total = readNumber(in, header >> 2);
            if (total == 0) throw ProtocolError("A message of the RDP server has no length.");
            useData(id, total, in.rest());
            break;
        }
        case Command::Data: useData(id, 0, in.rest()); break;
        case Command::Close: {
            const auto found = open_.find(id);
            if (found == open_.end()) break;
            found->second.channel->close();
            open_.erase(found);
            sendCommand(Command::Close, id, {});
            break;
        }
        default: throw ProtocolError("The RDP server sent a refused type of channel message.");
    }
}

void DynamicChannels::sendCommand(Command command, std::uint32_t id, ByteView contents) {
    // The first byte also tells the size of the number: 1, 2 or 4 bytes.
    const int size = id <= 0xFF ? 0 : id <= 0xFFFF ? 1 : 2;
    PduWriter out;
    out.add({static_cast<std::uint8_t>(static_cast<int>(command) << 4 | size)});
    if (size == 0) {
        out.u8(static_cast<std::uint8_t>(id));
    } else if (size == 1) {
        out.le16(id);
    } else {
        out.le32(id);
    }
    send(out.add(contents).data());
}

void DynamicChannels::create(std::uint32_t id, PduReader in) {
    constexpr std::uint32_t kSuccess = 0;
    constexpr std::uint32_t kNotAvailable = 0xC0000001;
    const ByteView text = in.rest();
    const std::string_view name(reinterpret_cast<const char*>(text.data()),
                                static_cast<std::size_t>(std::find(text.begin(), text.end(), 0) -
                                                         text.begin()));
    const auto found = std::find_if(known_.begin(), known_.end(),
                                    [&](const DynamicChannel* item) { return item->name() == name; });
    if (found != known_.end()) {
        // A new channel replaces the one before.
        std::erase_if(open_, [&](const auto& item) { return item.second.channel == *found; });
        (*found)->open(id);
        open_[id] = {*found, 0, {}};
    }
    sendCommand(Command::Create, id,
                PduWriter().le32(found != known_.end() ? kSuccess : kNotAvailable).data());
    if (found != known_.end()) (*found)->opened();
}

void DynamicChannels::useData(std::uint32_t id, std::size_t total, ByteView data) {
    const auto found = open_.find(id);
    if (found == open_.end()) return;  // The server can send data before it knows about the end.
    Open& open = found->second;
    if (total == 0 && open.left == 0) return open.channel->useMessage(PduReader(data));
    if (total > 0) {
        if (total > open.channel->maxMessage()) {
            throw LimitError("A message of the RDP server is too large.");
        }
        open.parts.clear();
        open.left = total;
    }
    if (data.size() > open.left) throw ProtocolError("A message of the RDP server is too long.");
    open.parts.insert(open.parts.end(), data.begin(), data.end());
    open.left -= data.size();
    if (open.left == 0) open.channel->useMessage(PduReader(open.parts));
}

}  // namespace solidvnc::rdp
