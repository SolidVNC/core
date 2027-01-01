// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The sound in the channel between two SolidVNC computers.
#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <vector>

#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/peer_listener.h"
#include "solidvnc/base/sound.h"

namespace solidvnc::rfb {

/**
 * Keeps the sound that the server must send. The list has a limit in time. If
 * the network is too slow, the oldest sound goes, because late sound does not help.
 */
class SoundSender {
public:
    /** The longest sound in one message. */
    static constexpr int kPieceMs = 20;

    /** The longest sound that waits. */
    static constexpr int kMaxWaitMs = 200;

    /**
     * Add sound.
     * @param format   The format.
     * @param samples  The samples.
     * @return False if the format or the number of samples is not correct.
     */
    bool put(const SoundFormat& format, std::span<const std::int16_t> samples);

    /** Tell if there is sound to send. */
    bool empty() const noexcept { return pieces_.empty(); }

    /**
     * Get the data of the next message. A new format has its own message.
     * @param out  An empty message. empty() must be false.
     */
    void take(ByteWriter& out);

    /** Remove the sound, and send the format again before the next sound. */
    void restart();

private:
    /** The sound for one message. */
    struct Piece {
        SoundFormat format;
        std::vector<std::int16_t> samples;

        /** Get the length of the sound. */
        double milliseconds() const {
            return 1000.0 * static_cast<double>(samples.size()) / format.channels / format.rate;
        }
    };

    std::deque<Piece> pieces_;
    double waiting_ = 0;               ///< The length of all pieces, in milliseconds.
    std::optional<SoundFormat> sent_;  ///< The format that the client knows.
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

    std::optional<SoundFormat> format_;  ///< Empty before the first format that is known.
    std::vector<std::int16_t> samples_;
};

}  // namespace solidvnc::rfb
