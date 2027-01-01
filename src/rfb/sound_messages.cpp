// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "sound_messages.h"

#include <algorithm>
#include <utility>

#include "messages.h"
#include "solidvnc/base/error.h"

namespace solidvnc::rfb {
namespace {

constexpr std::uint8_t kFormat = 1;   ///< The type of a message with a format.
constexpr std::uint8_t kSamples = 2;  ///< The type of a message with sound.

/**
 * Tell if the channel can have a format.
 * @param rate      The samples of one channel in each second.
 * @param channels  The number of channels.
 */
constexpr bool isCorrect(std::int64_t rate, int channels) {
    return rate >= 8000 && rate <= 192000 && (channels == 1 || channels == 2);
}

/** Stop because the other side does not obey the protocol. */
[[noreturn]] void failSound() {
    throw ProtocolError("The server sent an incorrect message about the sound.");
}

}  // namespace

bool SoundSender::put(const SoundFormat& format, std::span<const std::int16_t> samples) {
    if (!isCorrect(format.rate, format.channels) || samples.empty() ||
        samples.size() % static_cast<std::size_t>(format.channels) != 0) {
        return false;
    }
    if (!pieces_.empty() && !pieces_.back().complete() && pieces_.back().format != format) {
        pieces_.pop_back();
    }
    while (!samples.empty()) {
        if (pieces_.empty() || pieces_.back().complete()) pieces_.push_back({format, {}});
        Piece& piece = pieces_.back();
        const auto part =
            samples.first(std::min(samples.size(), piece.fullSize() - piece.samples.size()));
        piece.samples.insert(piece.samples.end(), part.begin(), part.end());
        samples = samples.subspan(part.size());
        if (pieces_.size() > kMaxPieces) pieces_.pop_front();
    }
    return true;
}

void SoundSender::take(ByteWriter& out) {
    const Piece& piece = pieces_.front();
    if (!encoder_ || sent_ != piece.format) {
        sent_ = piece.format;
        encoder_ = makeSoundEncoder(sent_, bitRate_);
        out.u8(kFormat).u8(static_cast<std::uint8_t>(encoder_->method()))
            .u8(static_cast<std::uint8_t>(sent_.channels))
            .u32(static_cast<std::uint32_t>(sent_.rate));
        return;
    }
    // The encoder comes after the removal of old sound, thus it knows what the client gets.
    encoder_->encode(piece.samples, out.u8(kSamples));
    pieces_.pop_front();
}

void SoundSender::restart() {
    pieces_.clear();
    encoder_.reset();
}

void SoundReader::read(std::uint8_t type, std::span<const std::uint8_t> data,
                       PeerListener& listener) {
    if (type == kFormat) return readFormat(data);
    if (type != kSamples || !decoder_) return;
    if (data.empty()) failSound();
    const std::span<const std::int16_t> samples = decoder_->decode(data);
    if (samples.empty()) failSound();
    listener.onSound(format_, samples);
}

void SoundReader::readFormat(std::span<const std::uint8_t> data) {
    if (data.size() < 6) failSound();
    const int channels = data[1];
    const auto rate = static_cast<std::uint32_t>(readNumber(data.subspan(2, 4)));
    if (!isCorrect(rate, channels)) failSound();
    format_ = {static_cast<int>(rate), channels};
    // A newer server can have a method that this client does not know. Ignore its sound.
    decoder_ = makeSoundDecoder(static_cast<SoundMethod>(data[0]), format_);
}

}  // namespace solidvnc::rfb
