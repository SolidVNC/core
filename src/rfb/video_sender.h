// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "solidvnc/base/byte_writer.h"
#include "solidvnc/rfb/server_screen.h"
#include "solidvnc/video/video_codec.h"

namespace solidvnc::rfb {

/** Encodes the video area of a screen for one client (Open H.264 encoding). */
class VideoSender {
public:
    /**
     * Make a sender.
     * @param codec  Makes the encoders. It must exist longer than this object.
     */
    explicit VideoSender(const video::VideoCodec& codec) : codec_(codec) {}

    /**
     * Encode the area as it is now.
     * @param screen  The screen.
     * @param area    The area. A new area starts a new video.
     * @param bitRate  The bits for one second.
     * @param out     Receives one rectangle with its header.
     * @return False if the computer cannot encode the video. Then do not use this object again.
     */
    bool encode(const ServerScreen& screen, const Rect& area, int bitRate, ByteWriter& out);

    /** End the video. The next area starts a new one. */
    void stop() { encoder_.reset(); }

private:
    const video::VideoCodec& codec_;
    std::unique_ptr<video::VideoEncoder> encoder_;
    Rect area_;
    int bitRate_ = 0;
    std::vector<Pixel> pixels_;
    std::vector<std::uint8_t> frame_;
};

}  // namespace solidvnc::rfb
