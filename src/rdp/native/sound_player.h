// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <functional>
#include <span>
#include <utility>
#include <vector>

#include "../samples.h"
#include "pdu.h"

namespace solidvnc::rdp {

/**
 * The protocol for the sound of a session, without compression (MS-RDPEA). A
 * channel of SoundChannel or DynamicSoundChannel carries its messages.
 *
 * The two computers first select the formats. The server then sends blocks of
 * samples, and the client confirms each one.
 */
class SoundPlayer {
public:
    /** Receives the samples. It must not wait. */
    using Receiver =
        std::function<void(const SoundFormat& format, std::span<const std::int16_t> samples)>;

    /** Sends a message to the server. */
    using Sender = std::function<void(ByteView message)>;

    /**
     * Make the player.
     * @param receiver  Receives the samples.
     * @param sender    Sends the answers.
     */
    SoundPlayer(Receiver receiver, Sender sender)
        : receiver_(std::move(receiver)), sender_(std::move(sender)) {}

    /**
     * Use a message of the server.
     * @param in  The message.
     */
    void useMessage(PduReader in);

private:
    enum class Type : std::uint8_t;

    /** The data about a block of samples. */
    struct Block {
        std::uint16_t time = 0;    ///< The time of the server.
        std::uint16_t format = 0;  ///< The position in formats_.
        std::uint8_t number = 0;
    };

    /**
     * Send a message.
     * @param type      The type.
     * @param contents  The contents.
     */
    void sendMessage(Type type, const PduWriter& contents);

    /**
     * Select the formats that the client can play, and tell them to the server.
     * @param in  The formats of the server.
     */
    void selectFormats(PduReader in);

    /**
     * Read the data about a block.
     * @param in  The message.
     */
    static Block readBlock(PduReader& in);

    /**
     * Play a block and confirm it.
     * @param block  The data about the block.
     * @param data   The bytes of the samples.
     */
    void play(const Block& block, ByteView data);

    Receiver receiver_;
    Sender sender_;
    SampleReader samples_;
    std::vector<SoundFormat> formats_;
    bool waiting_ = false;  ///< The next message has no type. It is the remaining part of a block.
    Block block_;           ///< The block that is not complete.
    Bytes start_;           ///< The first bytes of this block.
};

}  // namespace solidvnc::rdp
