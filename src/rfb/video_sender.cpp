// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "video_sender.h"

#include "rectangles.h"
#include "solidvnc/rfb/encodings.h"
#include "video_rectangle.h"

namespace solidvnc::rfb {

bool VideoSender::encode(const ServerScreen& screen, const Rect& area, int bitRate, ByteWriter& out) {
    const bool start = !encoder_ || area != area_;
    const Size size{area.width, area.height};
    if (start) {
        // The hardware can have a limit for the number of encoders.
        encoder_.reset();
        encoder_ = codec_.makeEncoder({size, 30, bitRate});
        area_ = area;
        if (!encoder_) return false;
    } else if (bitRate != bitRate_) {
        encoder_->setBitRate(bitRate);
    }
    bitRate_ = bitRate;
    pixels_.resize(static_cast<std::size_t>(size.area()));
    screen.copy(area, pixels_);
    frame_.clear();
    if (!encoder_->encode(pixels_.data(), area.width, start, frame_)) return false;
    putHeader(out, area, encoding::kH264);
    out.u32(static_cast<std::uint32_t>(frame_.size())).u32(start ? kResetAllContexts : 0).bytes(frame_);
    return true;
}

}  // namespace solidvnc::rfb
