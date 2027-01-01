// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <cstddef>
#include <optional>

#include "solidvnc/base/framebuffer.h"

namespace solidvnc::rfb {

/**
 * Selects the bit rate of a video from the speed of the network.
 *
 * The time from an update to the next request of the client has a constant part
 * (the distance, the work of the client) and a part that grows with the size.
 * The object finds the line through the last pairs of size and time. Thus a
 * client that is far away or slow does not look like a slow network.
 */
class VideoRate {
public:
    using Time = std::chrono::steady_clock::time_point;

    /**
     * Get the bit rate for the next frame.
     * @param size  The size of the video.
     * @return The bits for one second with 30 frames.
     */
    int bitRate(Size size);

    /**
     * Tell that an update with a frame goes to the client.
     * @param bytes  The size of the update.
     * @param now    The time.
     */
    void sent(std::size_t bytes, Time now) { waiting_ = Sent{static_cast<double>(bytes), now}; }

    /**
     * Tell that the client asks for the next update.
     * @param now  The time.
     */
    void answered(Time now);

private:
    /** An update without an answer. */
    struct Sent {
        double bytes;
        Time time;
    };

    /**
     * Add one pair to the sums. Old pairs lose their weight.
     * @param bytes    The size.
     * @param seconds  The time.
     */
    void add(double bytes, double seconds);

    /**
     * Calculate the best bit rate for the network.
     * @return The rate, or no value if the sizes are too equal to find it.
     */
    std::optional<double> wanted() const;

    std::optional<Sent> waiting_;
    double weight_ = 0, bytes_ = 0, seconds_ = 0, bytesSquared_ = 0, product_ = 0;
    int frames_ = 0;    ///< The frames after the last change.
    double time_ = 0;   ///< The seconds of these frames.
    double most_ = 0;  ///< The rate for a fast network.
    double rate_ = 0;
};

}  // namespace solidvnc::rfb
