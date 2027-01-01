// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "virtual_channel.h"

#include <cstdio>
#include <string>

#include "mcs.h"
#include "transport.h"

namespace solidvnc::rdp {
namespace {

// The flags of a part (MS-RDPBCGR 2.2.6.1.1).
constexpr std::uint32_t kFirst = 1;
constexpr std::uint32_t kLast = 2;
constexpr std::uint32_t kShowFlags = 0x10;  ///< The program of the server gets these flags.
constexpr std::uint32_t kCompressed = 0x00200000;

/** The largest part that all servers accept. */
constexpr std::size_t kPartSize = 1600;

/** TEMPORARY: show a message. */
void trace(const char* way, std::string_view name, ByteView data) {
    std::string line;
    for (std::size_t i = 0; i < std::min<std::size_t>(data.size(), 70); ++i) {
        char hex[4];
        std::snprintf(hex, sizeof hex, "%02x ", data[i]);
        line += hex;
    }
    std::fprintf(stderr, "TRACE %s %.*s %zu: %s\n", way, static_cast<int>(name.size()), name.data(), data.size(), line.c_str());
}

}  // namespace

ChannelRequest VirtualChannel::request() const noexcept { return {name_, showsFlags_}; }

void VirtualChannel::open(std::uint16_t user, std::uint16_t id) noexcept {
    user_ = user;
    id_ = id;
}

void VirtualChannel::receive(PduReader in) {
    if (name_ != "cliprdr") trace("in", name_, in.rest());
    const std::size_t total = in.u32();
    const std::uint32_t flags = in.u32();
    if (flags & kCompressed) throw ProtocolError("The RDP server used a refused compression.");
    if (flags & kFirst) {
        parts_.clear();
        ignore_ = total > maxMessage_;
    }
    const bool single = (flags & kFirst) && (flags & kLast);
    if (!ignore_ && !single) {
        if (parts_.size() + in.left() > maxMessage_) {
            throw LimitError("A message of the RDP server is too large.");
        }
        parts_.insert(parts_.end(), in.rest().begin(), in.rest().end());
    }
    if (!(flags & kLast)) return;
    if (!ignore_) useMessage(single ? in : PduReader(parts_));
    parts_.clear();
}

void VirtualChannel::send(ByteView message) {
    const std::scoped_lock lock(sendMutex_);
    if (name_ != "cliprdr") trace("out", name_, message);
    std::uint32_t flags = kFirst | (showsFlags_ ? kShowFlags : 0);
    for (ByteView rest = message; !rest.empty(); flags &= ~kFirst) {
        const ByteView part = rest.first(std::min(rest.size(), kPartSize));
        rest = rest.subspan(part.size());
        if (rest.empty()) flags |= kLast;
        PduWriter out;
        out.le32(static_cast<std::uint32_t>(message.size())).le32(flags).add(part);
        transport_.send(makeChannelData(user_, id_, out.data()));
    }
}

}  // namespace solidvnc::rdp
