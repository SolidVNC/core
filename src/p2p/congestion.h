// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace solidvnc::p2p {

using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;
using Duration = Clock::duration;

/** The largest packet, which each usual network can carry, also in a tunnel. */
inline constexpr std::size_t kMaxPacket = 1200;

/** What an acknowledgement tells about the network. */
struct AckSample {
    Time now;
    std::size_t bytes = 0;     ///< The data that is newly acknowledged.
    std::size_t inFlight = 0;  ///< The data that is still in the network.
    Duration rtt{};            ///< The time from the last acknowledged packet to its answer, or 0.
    double rate = 0;           ///< The speed of the delivery in bytes for each second, or 0.
    bool limited = false;      ///< The sender had no more data, thus the network can be faster.
    bool roundEnded = false;   ///< One round trip passed after the last sample with this value.
};

/** Selects how much data can be in the network, and how fast the sender gives it. */
class CongestionControl {
public:
    virtual ~CongestionControl() = default;

    /**
     * Use the data of an acknowledgement.
     * @param sample  The data.
     */
    virtual void onAck(const AckSample& sample) = 0;

    /**
     * Use the loss of packets.
     * @param now       The time.
     * @param sent      The time when the last lost packet started.
     * @param bytes     The data that is lost.
     * @param inFlight  The data that was in the network before.
     */
    virtual void onLoss(Time now, Time sent, std::size_t bytes, std::size_t inFlight) = 0;

    /** No acknowledgement came for a long time. */
    virtual void onSilence() = 0;

    /** Get the largest amount of data in the network, in bytes. */
    virtual std::size_t window() const = 0;

    /** Get the speed for the packets, in bytes for each second. */
    virtual double pacingRate() const = 0;
};

/** The usual method of TCP (RFC 9438), which uses all of the space in the routers. */
class CubicControl final : public CongestionControl {
public:
    void onAck(const AckSample& sample) override;
    void onLoss(Time now, Time sent, std::size_t bytes, std::size_t inFlight) override;
    void onSilence() override;

    /**
     * Continue from a different method.
     * @param window  The window of that method.
     */
    void start(double window);

    std::size_t window() const override { return static_cast<std::size_t>(window_); }
    double pacingRate() const override;

private:
    double window_ = 10.0 * kMaxPacket;
    double threshold_ = 1e18;  ///< The end of the slow start.
    double largest_ = 0;       ///< The window before the last loss.
    double rtt_ = 0;           ///< In seconds.
    Time epoch_{};
    Time recovery_{};          ///< The loss of older packets has no new effect.
    bool growing_ = false;
};

/**
 * Measures the speed and the delay of the network, and sends at this speed.
 *
 * The method does not fill the buffers of the routers until they lose packets,
 * thus the remote screen reacts quickly during a large transfer. A few lost
 * packets do not make it slow. It is a small form of the BBR method.
 *
 * A different transfer can fill the buffers. This method would then get almost
 * nothing, thus it uses the usual method of TCP until the buffers are empty.
 */
class RateControl final : public CongestionControl {
public:
    void onAck(const AckSample& sample) override;
    void onLoss(Time now, Time sent, std::size_t bytes, std::size_t inFlight) override;
    void onSilence() override;
    std::size_t window() const override;
    double pacingRate() const override;

private:
    /** The steps of the method. */
    enum class Phase {
        Start,    ///< Double the speed in each round trip.
        Drain,    ///< Remove the queue that the start made.
        Cruise,   ///< Use the measured speed, and try a higher one at intervals.
        Measure,  ///< Send little to see the delay without a queue.
    };

    /** Get the data for the measured speed and the smallest delay. */
    double bandwidthDelay() const;

    /** Get the largest speed of the last round trips. */
    double rate() const;

    /**
     * Change the speed at the end of a round trip.
     * @param sample  The data.
     */
    void endRound(const AckSample& sample);

    Phase phase_ = Phase::Start;
    std::array<double, 10> rates_{};  ///< The largest speed in each of the last round trips.
    std::size_t round_ = 0;
    double fullRate_ = 0;   ///< The speed when the start last became faster.
    int slowRounds_ = 0;    ///< The round trips of the start without a higher speed.
    std::size_t cycle_ = 0;
    double gain_ = 2.89;    ///< The factor for the speed.
    Duration baseRtt_{};    ///< The delay without a queue.
    Time baseTime_{};       ///< The time of baseRtt_.
    bool competes_ = false;  ///< A different transfer fills the buffers.
    CubicControl cubic_;
    Duration smallestRtt_{};
    Time smallestTime_{};   ///< The time of smallestRtt_.
    Time measureEnd_{};     ///< The time is 0 while there is too much data in the network.
    double limit_ = 0;      ///< The largest window after heavy loss, or 0.
    std::size_t roundLost_ = 0, roundBytes_ = 0;
};

}  // namespace solidvnc::p2p
