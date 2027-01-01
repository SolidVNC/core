// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The two channels that can carry the sound. New versions of Windows use the
// dynamic one if the client has dynamic channels. Other servers use the old one.
#pragma once

#include <utility>

#include "dynamic_channels.h"
#include "sound_player.h"

namespace solidvnc::rdp {

/** The virtual channel for the sound. */
class SoundChannel final : public VirtualChannel {
public:
    /**
     * Make the channel.
     * @param transport  The connection. It must exist longer than this object.
     * @param receiver   Receives the samples.
     */
    SoundChannel(Transport& transport, SoundPlayer::Receiver receiver)
        : VirtualChannel(transport, "rdpsnd", kMaxMessage),
          player_(std::move(receiver), [this](ByteView message) { send(message); }) {}

protected:
    void useMessage(PduReader in) override { player_.useMessage(in); }

private:
    static constexpr std::size_t kMaxMessage = 0xFFFF + 16;  ///< A 16-bit length and a header.

    SoundPlayer player_;
};

/** The dynamic channel for the sound. */
class DynamicSoundChannel final : public DynamicChannel {
public:
    /**
     * Make the channel.
     * @param channels  The object that carries the messages.
     * @param receiver  Receives the samples.
     */
    DynamicSoundChannel(DynamicChannels& channels, SoundPlayer::Receiver receiver)
        : DynamicChannel(channels, "AUDIO_PLAYBACK_DVC"),
          player_(std::move(receiver), [this](ByteView message) { send(message); }) {}

    void close() noexcept override {}
    void useMessage(PduReader in) override { player_.useMessage(in); }

private:
    SoundPlayer player_;
};

}  // namespace solidvnc::rdp
