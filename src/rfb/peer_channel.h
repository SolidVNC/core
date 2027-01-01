// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <span>
#include <string_view>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/feature.h"
#include "solidvnc/base/peer_listener.h"

namespace solidvnc::rfb {

/** The features that use the channel. */
inline constexpr Feature kPeerFeatures = Feature::Chat;

/** The two sides of the channel. */
enum class PeerSide { Client, Server };

/**
 * One side of the channel between two SolidVNC computers. The two sides use
 * the same class. docs/peer-channel.md has the format of the messages.
 *
 * The object does not send. It keeps the messages, and the session gets them
 * with take(). read() is only for the thread of the session. All threads can
 * use the other functions.
 */
class PeerChannel {
public:
    /**
     * Make a side of the channel. It is closed until start() or read().
     * @param side       This side.
     * @param permitted  The features that this side permits.
     * @param listener   Receives the events. It must exist longer than the channel.
     */
    PeerChannel(PeerSide side, Feature permitted, PeerListener& listener)
        : side_(side), listener_(listener), permitted_(permitted & kPeerFeatures) {}

    /** Tell if this side permits a feature, thus if the channel is useful. */
    bool useful() const;

    /** Tell the other side which features this side permits. Later calls do nothing. */
    void start();

    /** Tell if the two sides opened the channel. */
    bool started() const;

    /**
     * Change the features that this side permits.
     * @param permitted  The features.
     */
    void permit(Feature permitted);

    /** Get the features that the two sides permit now. */
    Feature features() const noexcept { return inUse_; }

    /**
     * Send a chat message.
     * @param text    The UTF-8 text.
     * @param sender  The name of the person who wrote it, or an empty text.
     * @return False if the text is empty or too long, or if chat is not in use.
     */
    bool sendChat(std::string_view text, std::string_view sender);

    /**
     * Read one message and use it.
     * @param reader  The data after the type of the VNC message.
     */
    void read(ByteReader& reader);

    /** Tell if there is a message to send. */
    bool hasOutput() const;

    /**
     * Get the next message to send.
     * @param out  The destination.
     * @return False if there is no message.
     */
    bool take(ByteWriter& out);

private:
    /** The parts of the channel. */
    enum class Part : std::uint8_t { Control = 0, Chat = 1 };

    /**
     * Add a message to the list. The caller has the lock.
     * @param part  The part of the channel.
     * @param data  The data.
     */
    void put(Part part, const ByteWriter& data);

    /** Add the Features message to the list. The caller has the lock. */
    void putFeatures();

    /**
     * Use a Features message.
     * @param data  The data after the type.
     */
    void readFeatures(std::span<const std::uint8_t> data);

    /**
     * Use a chat message.
     * @param data  The data after the type.
     */
    void readChat(std::span<const std::uint8_t> data);

    const PeerSide side_;
    PeerListener& listener_;
    std::atomic<Feature> inUse_{Feature::None};
    mutable std::mutex mutex_;  ///< Protects the values below.
    Feature permitted_;
    Feature other_ = Feature::None;  ///< The features that the other side permits.
    bool started_ = false;
    std::deque<ByteWriter> output_;
};

}  // namespace solidvnc::rfb
