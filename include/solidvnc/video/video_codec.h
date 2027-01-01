// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The H.264 functions of the operating system. Refer to docs/video.md.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "solidvnc/base/framebuffer.h"

namespace solidvnc::video {

/** The properties of a video that an encoder makes. */
struct VideoFormat {
    Size size;                ///< The width and the height are even numbers.
    int framesPerSecond = 30; ///< The usual number of frames in one second.
    int bitRate = 0;          ///< The bits for one second with that number of frames.
};

/** Makes the H.264 data of one video. Each picture gives one frame immediately. */
class VideoEncoder {
public:
    virtual ~VideoEncoder() = default;

    /**
     * Encode one picture.
     * @param pixels    The first pixel. The picture has the size of the format.
     * @param stride    The number of pixels from one row to the next.
     * @param keyFrame  True if the frame must not use the frames before it. The
     *                  first frame is always such a frame.
     * @param out       Receives the frame after its contents, with start codes.
     * @return False if the encoder stopped. Then do not use it again.
     */
    virtual bool encode(const Pixel* pixels, std::ptrdiff_t stride, bool keyFrame,
                        std::vector<std::uint8_t>& out) = 0;

    /**
     * Change the bit rate for the next frames. An encoder that cannot do it keeps its rate.
     * @param bitRate  The bits for one second.
     */
    virtual void setBitRate(int bitRate) = 0;
};

/** The place for a decoded picture. */
struct VideoTarget {
    Pixel* pixels = nullptr;    ///< The first pixel.
    std::ptrdiff_t stride = 0;  ///< The number of pixels from one row to the next.
    Size size;                  ///< The part to copy. It is not larger than the video.
};

/** Reads the H.264 data of one video. */
class VideoDecoder {
public:
    virtual ~VideoDecoder() = default;

    /**
     * Decode one frame.
     * @param frame   One full frame, with start codes.
     * @param target  Receives the left top part of the picture. The top bytes become zero.
     * @return False if the decoder stopped. Then do not use it again.
     */
    virtual bool decode(std::span<const std::uint8_t> frame, const VideoTarget& target) = 0;
};

/** Makes encoders and decoders. All threads can use one object. */
class VideoCodec {
public:
    virtual ~VideoCodec() = default;

    /**
     * Make an encoder. The function can use a part of a second.
     * @param format  The properties of the video.
     * @return The encoder, or null if the computer cannot encode this video.
     */
    virtual std::unique_ptr<VideoEncoder> makeEncoder(const VideoFormat& format) const = 0;

    /**
     * Make a decoder.
     * @param size  The size of the video.
     * @return The decoder, or null if the computer cannot decode this video.
     */
    virtual std::unique_ptr<VideoDecoder> makeDecoder(Size size) const = 0;

    /** Tell if the computer can possibly decode video. */
    virtual bool canDecode() const = 0;
};

/**
 * Get the functions of the operating system. SolidVNC has no H.264 functions of its own.
 * The first call can use some seconds, thus do not call it in the thread of the windows.
 * @return The functions, or null if the system has none.
 */
const VideoCodec* systemCodec();

}  // namespace solidvnc::video
