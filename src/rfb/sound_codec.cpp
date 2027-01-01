// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "sound_codec.h"

#include <opus.h>

#include <algorithm>
#include <new>
#include <stdexcept>
#include <vector>

namespace solidvnc::rfb {
namespace {

// --- No compression ---

/** Sends the samples as they are, in the little-endian sequence. */
class PcmEncoder final : public SoundEncoder {
public:
    SoundMethod method() const noexcept override { return SoundMethod::Pcm; }

    void encode(std::span<const std::int16_t> samples, ByteWriter& out) override {
        std::uint8_t* bytes = out.extend(samples.size() * 2);
        for (const std::int16_t sample : samples) {
            *bytes++ = static_cast<std::uint8_t>(sample);
            *bytes++ = static_cast<std::uint8_t>(sample >> 8);
        }
    }
};

/** Reads the data of PcmEncoder. */
class PcmDecoder final : public SoundDecoder {
public:
    /**
     * Make a decoder.
     * @param channels  The number of channels.
     */
    explicit PcmDecoder(int channels) : sampleSize_(2 * static_cast<std::size_t>(channels)) {}

    std::span<const std::int16_t> decode(std::span<const std::uint8_t> data) override {
        if (data.size() % sampleSize_ != 0) return {};
        samples_.resize(data.size() / 2);
        for (std::size_t i = 0; i < samples_.size(); ++i) {
            samples_[i] = static_cast<std::int16_t>(data[2 * i] | data[2 * i + 1] << 8);
        }
        return samples_;
    }

private:
    const std::size_t sampleSize_;  ///< The bytes of one sample of all channels.
    std::vector<std::int16_t> samples_;
};

// --- Opus ---

/** Removes the objects of Opus. */
struct OpusDeleter {
    void operator()(OpusEncoder* encoder) const { opus_encoder_destroy(encoder); }
    void operator()(OpusDecoder* decoder) const { opus_decoder_destroy(decoder); }
};

/**
 * Tell if Opus has a sample rate.
 * @param rate  The samples of one channel in each second.
 */
constexpr bool isOpusRate(int rate) {
    return rate == 8000 || rate == 12000 || rate == 16000 || rate == 24000 || rate == 48000;
}

/** Makes Opus packets. */
class OpusSoundEncoder final : public SoundEncoder {
public:
    /**
     * Make an encoder.
     * @param format   The format. isOpusRate() must be true for its rate.
     * @param bitRate  The bits for two channels in each second.
     */
    OpusSoundEncoder(const SoundFormat& format, int bitRate) : channels_(format.channels) {
        int error = OPUS_OK;
        encoder_.reset(opus_encoder_create(format.rate, channels_, OPUS_APPLICATION_AUDIO, &error));
        if (!encoder_) throw std::bad_alloc();
        const int bits = std::clamp(bitRate / 2 * channels_, 6000, 510000);
        opus_encoder_ctl(encoder_.get(), OPUS_SET_BITRATE(bits));
        opus_encoder_ctl(encoder_.get(), OPUS_SET_COMPLEXITY(kComplexity));
    }

    SoundMethod method() const noexcept override { return SoundMethod::Opus; }

    void encode(std::span<const std::int16_t> samples, ByteWriter& out) override {
        const std::size_t start = out.size();
        std::uint8_t* const packet = out.extend(kLargestPacket);
        const int size = opus_encode(encoder_.get(), samples.data(),
                                     static_cast<int>(samples.size()) / channels_, packet,
                                     kLargestPacket);
        if (size < 0) throw std::runtime_error("The compression of the sound failed.");
        out.truncate(start + static_cast<std::size_t>(size));
    }

private:
    static constexpr int kLargestPacket = 1275;
    static constexpr int kComplexity = 5;  ///< 0 to 10. 10 needs 40 % more time than 5.

    const int channels_;
    std::unique_ptr<OpusEncoder, OpusDeleter> encoder_;
};

/** Reads Opus packets. */
class OpusSoundDecoder final : public SoundDecoder {
public:
    /**
     * Make a decoder.
     * @param format  The format. isOpusRate() must be true for its rate.
     */
    explicit OpusSoundDecoder(const SoundFormat& format)
        : channels_(format.channels),
          samples_(static_cast<std::size_t>(format.rate / 1000 * kLongestMs * channels_)) {
        int error = OPUS_OK;
        decoder_.reset(opus_decoder_create(format.rate, channels_, &error));
        if (!decoder_) throw std::bad_alloc();
    }

    std::span<const std::int16_t> decode(std::span<const std::uint8_t> data) override {
        const int count = opus_decode(decoder_.get(), data.data(), static_cast<int>(data.size()),
                                      samples_.data(),
                                      static_cast<int>(samples_.size()) / channels_, 0);
        if (count <= 0) return {};
        return std::span(samples_).first(static_cast<std::size_t>(count * channels_));
    }

private:
    static constexpr int kLongestMs = 120;  ///< The longest sound in an Opus packet.

    const int channels_;
    std::vector<std::int16_t> samples_;
    std::unique_ptr<OpusDecoder, OpusDeleter> decoder_;
};

}  // namespace

std::unique_ptr<SoundEncoder> makeSoundEncoder(const SoundFormat& format, int bitRate) {
    if (bitRate > 0 && isOpusRate(format.rate)) {
        return std::make_unique<OpusSoundEncoder>(format, bitRate);
    }
    return std::make_unique<PcmEncoder>();
}

std::unique_ptr<SoundDecoder> makeSoundDecoder(SoundMethod method, const SoundFormat& format) {
    if (method == SoundMethod::Pcm) return std::make_unique<PcmDecoder>(format.channels);
    if (method == SoundMethod::Opus && isOpusRate(format.rate)) {
        return std::make_unique<OpusSoundDecoder>(format);
    }
    return nullptr;
}

}  // namespace solidvnc::rfb
