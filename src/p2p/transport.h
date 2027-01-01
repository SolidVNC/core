// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "congestion.h"

namespace solidvnc::p2p {

/** The secret of a connection. It is in each packet, so that a stranger cannot make one. */
using Token = std::array<std::uint8_t, 8>;

/** Keeps bytes in their sequence. The memory grows when it is necessary. */
class ByteQueue {
public:
    std::size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }

    /**
     * Add bytes at the end.
     * @param data  The bytes.
     */
    void append(std::span<const std::uint8_t> data);

    /**
     * Copy bytes.
     * @param position  The position of the first byte, from the start of the queue.
     * @param out       The destination. The queue must have this data.
     */
    void copy(std::size_t position, std::span<std::uint8_t> out) const;

    /**
     * Remove bytes at the start.
     * @param count  The number.
     */
    void drop(std::size_t count);

private:
    std::vector<std::uint8_t> ring_;  ///< The size is a power of 2.
    std::size_t start_ = 0;
    std::size_t size_ = 0;
};

/** The first byte of a packet. A STUN message starts with a number below 64. */
inline constexpr std::uint8_t kTransportPacket = 0x80;

/**
 * Carries a stream of bytes in packets that the network can lose.
 *
 * The class has no thread, no socket and no clock. Thus a test can use it in a
 * simulated network. docs/direct-connections.md has the format of the packets.
 *
 * The class does not encrypt the data. Use TLS in the stream.
 */
class Transport {
public:
    /** The data that waits in each direction. */
    static constexpr std::size_t kBuffer = 2 * 1024 * 1024;

    /**
     * Start a connection.
     * @param own      The secret that each received packet must have.
     * @param other    The secret of the other side.
     * @param control  The method for the speed.
     */
    Transport(const Token& own, const Token& other,
              std::unique_ptr<CongestionControl> control = std::make_unique<RateControl>());

    /**
     * Add data to send.
     * @param data  The data.
     * @return The number of bytes that there was space for.
     */
    std::size_t write(std::span<const std::uint8_t> data);

    /** Tell the other side that no more data comes. */
    void finish() noexcept { finished_ = true; }

    /**
     * Get received data.
     * @param out  The destination.
     * @return The number of bytes.
     */
    std::size_t read(std::span<std::uint8_t> out);

    /** Tell if read() has data. */
    bool readable() const noexcept { return !received_.empty(); }

    /** Tell if all data of the other side is read and no more comes. */
    bool ended() const noexcept { return end_ && *end_ == readOffset_; }

    /** Tell if the other side has all data and the end. */
    bool delivered() const noexcept { return endAcknowledged_ && output_.empty(); }

    /**
     * Use a packet of the other side.
     * @param packet  The packet. The function ignores an incorrect one.
     * @param now     The time.
     * @return True if the packet belongs to this connection.
     */
    bool receive(std::span<const std::uint8_t> packet, Time now);

    /**
     * Make the next packet.
     * @param packet  Receives the packet.
     * @param now     The time.
     * @return False if there is nothing to send now.
     */
    bool nextPacket(std::vector<std::uint8_t>& packet, Time now);

    /** Get the time for the next call of nextPacket(), if no packet comes. */
    Time nextTime() const;

    /** Get the time of the last packet of the other side. */
    Time lastReceived() const noexcept { return lastReceived_; }

    /** Get the usual time for a packet and its answer. */
    Duration rtt() const noexcept { return smoothRtt_; }

private:
    static constexpr std::uint64_t kFirstReorder = 3;

    /** A part of the stream. */
    struct Part {
        std::uint64_t offset = 0;
        std::size_t size = 0;
        bool end = false;  ///< The stream ends after this part.
    };

    /** A packet with data that is not acknowledged. */
    struct Sent {
        Part part;
        std::size_t bytes = 0;  ///< The size of the packet.
        Time time;
        std::uint64_t delivered = 0;  ///< The value of delivered_ at the start.
        Time deliveredTime;
        Time sampleStart;  ///< The value of sampleStart_ at the start.
        bool limited = false;
    };

    /** The numbers of received packets that follow each other. */
    struct Range {
        std::uint64_t first;
        std::uint64_t last;
    };

    /**
     * Use the acknowledgements in a packet.
     * @param ranges  The ranges, with the newest first.
     * @param delay   The time that the other side waited before its answer.
     * @param now     The time.
     */
    void acknowledge(std::span<const Range> ranges, Duration delay, Time now);

    /**
     * Wait longer for packets in the incorrect sequence, if a lost packet was only late.
     * @param ranges  The ranges of an answer.
     */
    void findLate(std::span<const Range> ranges);

    /**
     * Find the lost packets.
     * @param now  The time.
     */
    void findLost(Time now);

    /**
     * Send a part again.
     * @param sent  The lost packet.
     */
    void repeat(const Sent& sent);

    /**
     * Remember that the other side has a part, and release the space.
     * @param part  The part.
     */
    void complete(const Part& part);

    /**
     * Remember the number of a received packet.
     * @param number  The number.
     * @return False if the packet came before.
     */
    bool remember(std::uint64_t number);

    /**
     * Keep the data of a packet, and add it to the stream if it is the next part.
     * @param offset  The position in the stream.
     * @param data    The data.
     */
    void store(std::uint64_t offset, std::span<const std::uint8_t> data);

    /**
     * Get the next part to send.
     * @param space  The largest size.
     * @return The part, or nothing. A part without data asks for an answer only.
     */
    std::optional<Part> nextPart(std::size_t space);

    /** Tell if there is a part to send. */
    bool hasPart() const;

    /** Get the time after which a packet without an answer makes a new one. */
    Duration probeTimeout() const;

    const Token own_, other_;
    std::unique_ptr<CongestionControl> control_;

    // The data to send. The first byte has the position base_.
    ByteQueue output_;
    std::uint64_t base_ = 0;
    std::uint64_t nextOffset_ = 0;      ///< The first byte that is not sent.
    std::uint64_t allowed_ = kBuffer;   ///< The other side has space until this position.
    std::map<std::uint64_t, std::uint64_t> completed_;  ///< The parts after base_ that the other side has, as start and end.
    std::deque<Part> repeats_;
    bool finished_ = false;
    bool endSent_ = false;
    bool endAcknowledged_ = false;

    std::map<std::uint64_t, Sent> inFlight_;
    std::size_t bytesInFlight_ = 0;
    std::uint64_t nextNumber_ = 0;
    std::uint64_t largestAcknowledged_ = 0;
    std::deque<std::uint64_t> lost_;  ///< The last packets without an answer, to find those that were only late.
    std::uint64_t reorder_ = kFirstReorder;  ///< A packet is lost after the answers to this number of later ones.
    std::uint64_t roundEnd_ = 0;     ///< The round trip ends with the answer to this packet.
    std::uint64_t delivered_ = 0;
    Time deliveredTime_{};
    Time sampleStart_{};             ///< The start of the last acknowledged packet.
    Time lossTime_ = Time::max();    ///< A packet without an answer is then lost.
    std::uint64_t limitedUntil_ = 0;  ///< Until this value of delivered_, the sender had no more data.

    Duration smoothRtt_{}, rttVariation_{}, lastRtt_{};
    Time nextPacing_{};
    Time lastSent_{};   ///< The last packet with data.
    int silences_ = 0;  ///< The number of times without an answer.
    int probes_ = 0;    ///< The packets to send without a look at the window.

    // The received data.
    ByteQueue received_;
    std::uint64_t readOffset_ = 0;
    std::uint64_t receivedOffset_ = 0;  ///< The end of the data in received_.
    std::map<std::uint64_t, std::vector<std::uint8_t>> early_;  ///< The parts after receivedOffset_.
    std::optional<std::uint64_t> end_;
    std::uint64_t announced_ = kBuffer;  ///< The last space that the other side knows.

    std::vector<Range> ranges_;  ///< With the newest first.
    int unanswered_ = 0;         ///< The received packets without an acknowledgement.
    Time answerTime_ = Time::max();
    Time newestTime_{};
    Time lastReceived_{};
};

}  // namespace solidvnc::p2p
