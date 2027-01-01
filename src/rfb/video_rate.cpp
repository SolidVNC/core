// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "video_rate.h"

#include <algorithm>
#include <limits>

namespace solidvnc::rfb {
namespace {

constexpr double kFramesPerSecond = 30;
constexpr int kFramesForStep = 10;       ///< The rate changes after this number of frames.
constexpr int kFewestFrames = 4;         ///< On a slow network, this number is sufficient
constexpr double kTimeForStep = 0.7;     ///< after these seconds.
constexpr double kMemory = 0.9;          ///< The part of the weight that stays after each frame.
constexpr double kSmallestSpread = 0.02; ///< A smaller difference of the sizes tells nothing.
constexpr double kUsualTime = 0.028;     ///< The seconds that one frame can use the network.

}  // namespace

int VideoRate::bitRate(Size size) {
    // 0.1 bits for each pixel of each frame is usual for video.
    const double most = std::clamp(static_cast<double>(size.area()) * 3, 300e3, 25e6);
    // Without a limit from the network, a larger video gets its full rate immediately.
    if (rate_ >= most_) rate_ = most;
    most_ = most;
    rate_ = std::clamp(rate_, most / 20, most);
    return static_cast<int>(rate_);
}

void VideoRate::answered(Time now) {
    if (!waiting_) return;
    const std::chrono::duration<double> time = now - waiting_->time;
    add(waiting_->bytes, time.count());
    waiting_.reset();
    ++frames_;
    time_ += time.count();
    if (frames_ < kFramesForStep && (frames_ < kFewestFrames || time_ < kTimeForStep)) return;
    frames_ = 0;
    time_ = 0;
    if (const std::optional<double> best = wanted()) {
        // Go down quickly and up slowly.
        rate_ = std::clamp(std::clamp(*best, rate_ / 2, rate_ * 1.25), most_ / 20, most_);
    }
}

void VideoRate::add(double bytes, double seconds) {
    weight_ = weight_ * kMemory + 1;
    bytes_ = bytes_ * kMemory + bytes;
    seconds_ = seconds_ * kMemory + seconds;
    bytesSquared_ = bytesSquared_ * kMemory + bytes * bytes;
    product_ = product_ * kMemory + bytes * seconds;
}

std::optional<double> VideoRate::wanted() const {
    const double bytes = bytes_ / weight_;
    const double seconds = seconds_ / weight_;
    const double variance = bytesSquared_ / weight_ - bytes * bytes;
    const double covariance = product_ / weight_ - bytes * seconds;
    const double spread = bytes * kSmallestSpread;
    if (seconds <= 0 || variance < spread * spread) return std::nullopt;
    if (covariance <= 0) return std::numeric_limits<double>::max();
    // The network is not slower than all bytes in all of the time.
    const double speed = std::max(variance / covariance, bytes / seconds);
    const double constantTime = seconds - bytes / speed;
    // If the client is far away, smaller frames do not help much. Thus use more time.
    return speed * 8 * kFramesPerSecond * std::max(kUsualTime, constantTime / 2);
}

}  // namespace solidvnc::rfb
