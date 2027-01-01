// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The sound in the channel between two SolidVNC computers.
#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <span>
#include <vector>

#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/peer_listener.h"
#include "solidvnc/base/sound.h"
#include "sound_codec.h"

namespace solidvnc::rfb {

/**
 * Keeps the sound that the server must send. The list has a limit in time. If
 * the network is too slow, the oldest sound goes, because late sound does not help.
 */
class SoundSender {
public:
    /** The largest number of pieces that wait, for 200 ms. */
    static constexpr std::size_t kMaxPieces = 200 / kSoundPieceMs;

    /**
     * Make an empty list.
     * @param bitRate  The value for makeSoundEncoder().
     */
    explicit SoundSender(int bitRate) : bitRate_(bitRate) {}

    /**
     * Add sound.
     * @param format   The format.
     * @param samples  The samples.
     * @return False if the format or the number of samples is not correct.
     */
    bool put(const SoundFormat& format, std::span<const std::int16_t> samples);

    /** Tell if there is no complete piece to send. */
    bool empty() const noexcept { return pieces_.empty() || !pieces_.front().complete(); }

    /**
     * Get the data of the next message. A new format has its own message.
     * @param out  An empty message. empty() must be false.
     */
    void take(ByteWriter& out);

    /** Remove the sound, and send the format again before the next sound. */
    void restart();

private:
    /** The sound for one message. Only the last piece can be incomplete. */
    struct Piece {
        SoundFormat format;
        std::vector<std::int16_t> samples;

        /** Get the number of samples of a complete piece. */
        std::size_t fullSize() const {
            return static_cast<std::size_t>(format.rate * kSoundPieceMs / 1000 * format.channels);
        }
        bool complete() const { return samples.size() == fullSize(); }
    };

    const int bitRate_;
    std::deque<Piece> pieces_;
    SoundFormat sent_;                       ///< The format that the client knows.
    std::unique_ptr<SoundEncoder> encoder_;  ///< Null if the client knows no format.
};

/** Reads the messages with sound at the client. */
class SoundReader {
public:
    /**
     * Use a message.
     * @param type      The type of the message.
     * @param data      The data after the type.
     * @param listener  Receives the sound.
     */
    void read(std::uint8_t type, std::span<const std::uint8_t> data, PeerListener& listener);

private:
    /**
     * Use a message with a format.
     * @param data  The data after the type.
     */
    void readFormat(std::span<const std::uint8_t> data);

    SoundFormat format_;
    std::unique_ptr<SoundDecoder> decoder_;  ///< Null if this client cannot use the sound.
};

}  // namespace solidvnc::rfb
