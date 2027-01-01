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
constexpr std::uint8_t kPcm = 0;      ///< The method without compression.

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
    const auto largest = static_cast<std::size_t>(format.rate * kPieceMs / 1000 * format.channels);
    while (!samples.empty()) {
        const auto part = samples.first(std::min(samples.size(), largest));
        samples = samples.subspan(part.size());
        pieces_.push_back({format, {part.begin(), part.end()}});
        waiting_ += pieces_.back().milliseconds();
        while (waiting_ > kMaxWaitMs) {
            waiting_ -= pieces_.front().milliseconds();
            pieces_.pop_front();
        }
    }
    return true;
}

void SoundSender::take(ByteWriter& out) {
    const Piece& piece = pieces_.front();
    if (sent_ != piece.format) {
        sent_ = piece.format;
        out.u8(kFormat).u8(kPcm).u8(static_cast<std::uint8_t>(piece.format.channels))
            .u32(static_cast<std::uint32_t>(piece.format.rate));
        return;
    }
    out.u8(kSamples);
    std::uint8_t* bytes = out.extend(piece.samples.size() * 2);
    for (const std::int16_t sample : piece.samples) {
        *bytes++ = static_cast<std::uint8_t>(sample);
        *bytes++ = static_cast<std::uint8_t>(sample >> 8);
    }
    waiting_ = pieces_.size() == 1 ? 0 : waiting_ - piece.milliseconds();
    pieces_.pop_front();
}

void SoundSender::restart() {
    pieces_.clear();
    waiting_ = 0;
    sent_.reset();
}

void SoundReader::read(std::uint8_t type, std::span<const std::uint8_t> data,
                       PeerListener& listener) {
    if (type == kFormat) return readFormat(data);
    if (type != kSamples || !format_) return;
    if (data.empty() || data.size() % (std::size_t{2} * format_->channels) != 0) failSound();
    samples_.resize(data.size() / 2);
    for (std::size_t i = 0; i < samples_.size(); ++i) {
        samples_[i] = static_cast<std::int16_t>(data[2 * i] | data[2 * i + 1] << 8);
    }
    listener.onSound(*format_, samples_);
}

void SoundReader::readFormat(std::span<const std::uint8_t> data) {
    if (data.size() < 6) failSound();
    const int channels = data[1];
    const auto rate = static_cast<std::uint32_t>(readNumber(data.subspan(2, 4)));
    if (!isCorrect(rate, channels)) failSound();
    // A newer server can have a method that this client does not know. Ignore its sound.
    format_.reset();
    if (data[0] == kPcm) format_ = SoundFormat{static_cast<int>(rate), channels};
}

}  // namespace solidvnc::rfb
