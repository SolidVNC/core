// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "sound_channel.h"

#include <utility>

namespace solidvnc::rdp {
namespace {

/** The largest message: a 16-bit length and a header. */
constexpr std::size_t kMaxMessage = 0xFFFF + 16;
constexpr std::uint16_t kVersion = 6;  ///< The version with the message for the quality.
constexpr std::size_t kStartSize = 4;  ///< The bytes of a block that come in its first message.

}  // namespace

/** The types of the messages (MS-RDPEA 2.2.1). */
enum class SoundChannel::Type : std::uint8_t {
    Block = 2,
    Volume = 3,
    Confirm = 5,
    Training = 6,
    Formats = 7,
    Quality = 12,
    FullBlock = 13,
};

SoundChannel::SoundChannel(Transport& transport, Receiver receiver)
    : VirtualChannel(transport, "rdpsnd", kMaxMessage), receiver_(std::move(receiver)) {}

void SoundChannel::useMessage(PduReader in) {
    if (waiting_) {
        waiting_ = false;
        in.skip(kStartSize);  // The protocol has zeros in place of the first bytes.
        start_.insert(start_.end(), in.rest().begin(), in.rest().end());
        return play(block_, start_);
    }
    const auto type = static_cast<Type>(in.u8());
    in.skip(3);
    switch (type) {
        case Type::Formats: selectFormats(in); break;
        case Type::Training: {
            // The time and the size of the message.
            sendMessage(Type::Training, PduWriter().add(in.take(4)));
            break;
        }
        case Type::Volume: samples_.setVolume(in.u32()); break;
        case Type::Block: {
            block_ = readBlock(in);
            const ByteView start = in.take(kStartSize);
            start_.assign(start.begin(), start.end());
            waiting_ = true;
            break;
        }
        case Type::FullBlock: {
            const Block block = readBlock(in);
            in.skip(4);  // A second time.
            play(block, in.rest());
            break;
        }
        default: break;
    }
}

void SoundChannel::sendMessage(Type type, const PduWriter& contents) {
    PduWriter out;
    out.add({static_cast<std::uint8_t>(type), 0});
    out.le16(static_cast<std::uint32_t>(contents.size())).add(contents.data());
    send(out.data());
}

void SoundChannel::selectFormats(PduReader in) {
    constexpr std::uint32_t kPlays = 1;
    constexpr std::uint32_t kHasVolume = 2;
    constexpr std::uint32_t kHighQuality = 2;
    in.skip(4 + 4 + 4 + 2);
    const int count = in.u16();
    in.skip(1);
    const std::uint16_t version = in.u16();
    in.skip(1);
    formats_.clear();
    PduWriter list;
    for (int i = 0; i < count; ++i) {
        const std::uint16_t type = in.u16();
        const std::uint16_t channels = in.u16();
        const std::uint32_t rate = in.u32();
        in.skip(4 + 2);
        const std::uint16_t bits = in.u16();
        in.skip(in.u16());
        if (!isPlayable(type, channels, rate, bits)) continue;
        const std::uint32_t frame = channels * kSampleBits / 8U;
        list.le16(type).le16(channels).le32(rate).le32(rate * frame).le16(frame).le16(bits).le16(0);
        formats_.push_back({static_cast<int>(rate), channels});
    }
    PduWriter answer;
    answer.le32(kPlays | kHasVolume).le32(samples_.volume()).le32(0).le16(0);
    answer.le16(static_cast<std::uint32_t>(formats_.size())).zeros(1).le16(kVersion).zeros(1);
    sendMessage(Type::Formats, answer.add(list.data()));
    if (version >= kVersion) sendMessage(Type::Quality, PduWriter().le16(kHighQuality).le16(0));
}

SoundChannel::Block SoundChannel::readBlock(PduReader& in) {
    Block block;
    block.time = in.u16();
    block.format = in.u16();
    block.number = in.u8();
    in.skip(3);
    return block;
}

void SoundChannel::play(const Block& block, ByteView data) {
    if (block.format >= formats_.size()) {
        throw ProtocolError("The RDP server used a refused sound format.");
    }
    const SoundFormat& format = formats_[block.format];
    const std::span<const std::int16_t> samples = samples_.read(data, format.channels);
    if (!samples.empty()) receiver_(format, samples);
    sendMessage(Type::Confirm, PduWriter().le16(block.time).add({block.number, 0}));
}

}  // namespace solidvnc::rdp
