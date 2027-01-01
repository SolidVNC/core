// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "congestion.h"

#include <algorithm>
#include <cmath>

namespace solidvnc::p2p {
namespace {

using std::chrono::milliseconds;

constexpr double kStartWindow = 10.0 * kMaxPacket;
constexpr double kSmallestWindow = 4.0 * kMaxPacket;

/** The speed before the first measurement is the start window in this time. */
constexpr double kStartTime = 0.1;

/** The speeds of one cycle. The second one removes the queue of the first one. */
constexpr std::array<double, 8> kCycle{1.25, 0.75, 1, 1, 1, 1, 1, 1};

constexpr double kStartGain = 2.89;
constexpr double kWindowGain = 2;

/** The part of lost packets that shows a full buffer, and not only a bad radio connection. */
constexpr double kHeavyLoss = 0.1;

constexpr auto kMeasureInterval = milliseconds(10000);

/** The time for which the smallest delay is correct. The way through the network can change. */
constexpr auto kBaseLife = std::chrono::minutes(5);
constexpr auto kMeasureTime = milliseconds(200);

/**
 * Get a time in seconds.
 * @param time  The time.
 */
double seconds(Duration time) { return std::chrono::duration<double>(time).count(); }

}  // namespace

double RateControl::rate() const { return *std::ranges::max_element(rates_); }

double RateControl::bandwidthDelay() const { return rate() * seconds(smallestRtt_); }

void RateControl::onAck(const AckSample& sample) {
    if (competes_) cubic_.onAck(sample);
    if (sample.rtt > Duration{}) {
        if (baseRtt_ == Duration{} || sample.rtt <= baseRtt_ || sample.now - baseTime_ > kBaseLife) {
            baseRtt_ = sample.rtt;
            baseTime_ = sample.now;
        }
        if (smallestRtt_ == Duration{} || sample.rtt <= smallestRtt_) {
            smallestRtt_ = sample.rtt;
            smallestTime_ = sample.now;
        } else if (sample.now - smallestTime_ > kMeasureInterval && phase_ == Phase::Cruise) {
            phase_ = Phase::Measure;
            measureEnd_ = {};
            smallestRtt_ = sample.rtt;
            smallestTime_ = sample.now;
        }
    }
    double& best = rates_[round_ % rates_.size()];
    // A speed without sufficient data is only useful if it is higher.
    if (!sample.limited || sample.rate > rate()) best = std::max(best, sample.rate);
    roundBytes_ += sample.bytes;

    const auto cruise = [this] {
        phase_ = Phase::Cruise;
        cycle_ = 2;
        gain_ = kCycle[cycle_];
    };
    if (phase_ == Phase::Drain && static_cast<double>(sample.inFlight) <= bandwidthDelay()) cruise();
    if (phase_ == Phase::Measure) {
        if (measureEnd_ == Time{} && static_cast<double>(sample.inFlight) <= kSmallestWindow) {
            measureEnd_ = sample.now + std::max<Duration>(kMeasureTime, sample.rtt);
            smallestRtt_ = sample.rtt > Duration{} ? sample.rtt : smallestRtt_;
        } else if (measureEnd_ != Time{} && sample.now >= measureEnd_) {
            cruise();
            smallestTime_ = sample.now;
            const bool queue = smallestRtt_ > baseRtt_ * 3 / 2 + milliseconds(10);
            if (queue && !competes_) cubic_.start(kWindowGain * bandwidthDelay());
            competes_ = queue;
        }
    }
    if (sample.roundEnded) endRound(sample);
}

void RateControl::endRound(const AckSample& sample) {
    const bool heavy = static_cast<double>(roundLost_) > kHeavyLoss * static_cast<double>(roundLost_ + roundBytes_);
    roundLost_ = roundBytes_ = 0;
    if (phase_ == Phase::Start && !sample.limited) {
        if (rate() > fullRate_ * 1.25) {
            fullRate_ = rate();
            slowRounds_ = 0;
        } else {
            ++slowRounds_;
        }
        if (slowRounds_ >= 3 || heavy) {
            phase_ = Phase::Drain;
            gain_ = 1 / kStartGain;
        }
    } else if (phase_ == Phase::Cruise) {
        cycle_ = (cycle_ + 1) % kCycle.size();
        gain_ = kCycle[cycle_];
    }
    if (heavy) limit_ = std::max(kSmallestWindow, std::min(limit_ > 0 ? limit_ : 1e18, kWindowGain * bandwidthDelay()) * 0.85);
    else if (limit_ > 0) limit_ = limit_ * 1.05 > kWindowGain * bandwidthDelay() ? 0 : limit_ * 1.05;
    // Do not forget the speed while there is not sufficient data to measure it.
    if (!sample.limited) {
        ++round_;
        rates_[round_ % rates_.size()] = 0;
    }
}

void RateControl::onLoss(Time now, Time sent, std::size_t bytes, std::size_t inFlight) {
    roundLost_ += bytes;
    if (competes_) cubic_.onLoss(now, sent, bytes, inFlight);
}

void RateControl::onSilence() {
    limit_ = kSmallestWindow;
    cubic_.onSilence();
}

std::size_t RateControl::window() const {
    if (phase_ == Phase::Measure) return static_cast<std::size_t>(kSmallestWindow);
    if (competes_) return cubic_.window();
    const double gain = phase_ == Phase::Start ? kStartGain : kWindowGain;
    double window = std::max(kSmallestWindow, gain * bandwidthDelay() + 3.0 * kMaxPacket);
    if (phase_ == Phase::Start) window = std::max(window, kStartWindow);
    if (limit_ > 0) window = std::min(window, limit_);
    return static_cast<std::size_t>(window);
}

double RateControl::pacingRate() const {
    const double known = rate();
    if (known == 0) return kStartGain * kStartWindow / (smallestRtt_ > Duration{} ? seconds(smallestRtt_) : kStartTime);
    return competes_ ? cubic_.pacingRate() : gain_ * known;
}

void CubicControl::start(double window) {
    window_ = largest_ = std::max(kSmallestWindow, window);
    threshold_ = window_;
    growing_ = false;
}

void CubicControl::onAck(const AckSample& sample) {
    if (sample.rtt > Duration{}) rtt_ = rtt_ == 0 ? seconds(sample.rtt) : rtt_ * 0.875 + seconds(sample.rtt) * 0.125;
    if (sample.limited) return;
    if (window_ < threshold_) {
        window_ += static_cast<double>(sample.bytes);
        return;
    }
    constexpr double kFactor = 0.4, kDecrease = 0.7;
    if (!growing_) {
        growing_ = true;
        epoch_ = sample.now;
        largest_ = std::max(largest_, window_);
    }
    const double center = std::cbrt(largest_ / kMaxPacket * (1 - kDecrease) / kFactor);
    const double time = seconds(sample.now - epoch_) + rtt_;
    const double target = (kFactor * std::pow(time - center, 3) + largest_ / kMaxPacket) * kMaxPacket;
    const double step = std::clamp((target - window_) / window_, 0.01, 0.5);
    window_ += step * static_cast<double>(sample.bytes);
}

void CubicControl::onLoss(Time now, Time sent, std::size_t, std::size_t) {
    if (sent <= recovery_) return;
    recovery_ = now;
    largest_ = window_;
    window_ = std::max(kSmallestWindow, window_ * 0.7);
    threshold_ = window_;
    growing_ = false;
}

void CubicControl::onSilence() {
    threshold_ = std::max(kSmallestWindow, window_ / 2);
    window_ = kSmallestWindow;
    growing_ = false;
}

double CubicControl::pacingRate() const {
    return (window_ < threshold_ ? 2 : 1.25) * window_ / (rtt_ > 0 ? rtt_ : kStartTime);
}

}  // namespace solidvnc::p2p
