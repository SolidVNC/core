// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The methods for the sound in the channel between two SolidVNC computers.
#pragma once

#include <cstdint>
#include <memory>
#include <span>

#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/sound.h"

namespace solidvnc::rfb {

/** The length of the sound in one message. All methods use the same length. */
inline constexpr int kSoundPieceMs = 20;

/** The numbers of the methods in the format message. */
enum class SoundMethod : std::uint8_t { Pcm = 0, Opus = 1 };

/** Changes samples to the data of a message. */
class SoundEncoder {
public:
    virtual ~SoundEncoder() = default;

    /** Get the number of the method. */
    virtual SoundMethod method() const noexcept = 0;

    /**
     * Add the data for samples to a message.
     * @param samples  The samples for kSoundPieceMs.
     * @param out      The message.
     */
    virtual void encode(std::span<const std::int16_t> samples, ByteWriter& out) = 0;
};

/** Changes the data of a message to samples. */
class SoundDecoder {
public:
    virtual ~SoundDecoder() = default;

    /**
     * Get the samples of a message.
     * @param data  The data. It is not empty.
     * @return The samples, which are correct until the next call. They are
     *         empty if the data is not correct.
     */
    virtual std::span<const std::int16_t> decode(std::span<const std::uint8_t> data) = 0;
};

/**
 * Make the best encoder for a format. Opus has only some sample rates, for
 * example 48000. The sound of other formats has no compression.
 * @param format   The format.
 * @param bitRate  The bits for two channels in each second, or 0 for no compression.
 */
std::unique_ptr<SoundEncoder> makeSoundEncoder(const SoundFormat& format, int bitRate);

/**
 * Make a decoder.
 * @param method  The method.
 * @param format  The format.
 * @return The decoder, or null if there is none for the method and the format.
 */
std::unique_ptr<SoundDecoder> makeSoundDecoder(SoundMethod method, const SoundFormat& format);

}  // namespace solidvnc::rfb
