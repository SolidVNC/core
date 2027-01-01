// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The H.264 decoder of Android, with MediaCodec. Android has only the viewer of
// SolidVNC, thus there is no encoder.
#include <media/NdkMediaCodec.h>

#include <algorithm>
#include <chrono>
#include <vector>

#include "nv12.h"
#include "solidvnc/video/video_codec.h"

namespace solidvnc::video {
namespace {

constexpr char kH264[] = "video/avc";

/** The formats of the pictures (MediaCodecInfo.CodecCapabilities). */
enum class ColorFormat : std::int32_t { Planar = 19, SemiPlanar = 21 };

/** Decodes with MediaCodec. */
class Decoder final : public VideoDecoder {
public:
    /**
     * Make the decoder. Call working() before you use it.
     * @param size  The size of the video.
     */
    explicit Decoder(Size size) : size_(size), colors_(usualColors(size)) {
        // Some decoders do not accept the option for a low delay. They must start without it.
        if (!start(true)) start(false);
    }

    ~Decoder() override { close(); }

    /** Tell if the system accepted the format. */
    bool working() const noexcept { return codec_ != nullptr; }

    bool decode(std::span<const std::uint8_t> frame, const VideoTarget& target) override {
        for (const Unit& unit : units(frame)) {
            if (unit.type != UnitType::Sequence) continue;
            if (const std::optional<Sequence> sequence = readSequence(unit.data)) colors_ = sequence->colors;
        }
        return send(frame) && receive(target);
    }

private:
    static constexpr std::int64_t kWait = 1'000'000;  ///< The longest time for one step, in microseconds.

    /**
     * Start the decoder of the system.
     * @param lowDelay  Ask for a low delay. Android 11 and later know this option.
     * @return False if the system does not accept the format.
     */
    bool start(bool lowDelay) {
        codec_ = AMediaCodec_createDecoderByType(kH264);
        if (codec_ == nullptr) return false;
        AMediaFormat* const format = AMediaFormat_new();
        AMediaFormat_setString(format, "mime", kH264);
        AMediaFormat_setInt32(format, "width", size_.width);
        AMediaFormat_setInt32(format, "height", size_.height);
        if (lowDelay) AMediaFormat_setInt32(format, "low-latency", 1);
        const bool good = AMediaCodec_configure(codec_, format, nullptr, nullptr, 0) == AMEDIA_OK &&
                          AMediaCodec_start(codec_) == AMEDIA_OK;
        AMediaFormat_delete(format);
        if (!good) close();
        return good;
    }

    /** Stop the decoder of the system. */
    void close() {
        if (codec_ != nullptr) AMediaCodec_delete(codec_);
        codec_ = nullptr;
    }

    /**
     * Give a frame to the decoder.
     * @param frame  The frame.
     */
    bool send(std::span<const std::uint8_t> frame) {
        const ssize_t index = AMediaCodec_dequeueInputBuffer(codec_, kWait);
        if (index < 0) return false;
        std::size_t room = 0;
        std::uint8_t* const buffer = AMediaCodec_getInputBuffer(codec_, static_cast<std::size_t>(index), &room);
        if (buffer == nullptr || room < frame.size()) return false;
        std::copy(frame.begin(), frame.end(), buffer);
        time_ += 33'333;
        return AMediaCodec_queueInputBuffer(codec_, static_cast<std::size_t>(index), 0, frame.size(), time_, 0) ==
               AMEDIA_OK;
    }

    /**
     * Wait for the picture of the last frame.
     * @param target  Receives the picture.
     */
    bool receive(const VideoTarget& target) {
        using Clock = std::chrono::steady_clock;
        const auto end = Clock::now() + std::chrono::microseconds(kWait);
        for (;;) {
            const auto left = std::chrono::duration_cast<std::chrono::microseconds>(end - Clock::now()).count();
            if (left <= 0) return false;
            AMediaCodecBufferInfo info{};
            const ssize_t index = AMediaCodec_dequeueOutputBuffer(codec_, &info, left);
            if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                readFormat();
            } else if (index >= 0) {
                const bool good = copy(static_cast<std::size_t>(index), info, target);
                AMediaCodec_releaseOutputBuffer(codec_, static_cast<std::size_t>(index), false);
                if (!good || info.presentationTimeUs == time_) return good;
            }
        }
    }

    /** Read the positions of the pixels in the pictures. */
    void readFormat() {
        AMediaFormat* const format = AMediaCodec_getOutputFormat(codec_);
        std::int32_t color = 0;
        stride_ = size_.width;
        rows_ = size_.height;
        AMediaFormat_getInt32(format, "color-format", &color);
        AMediaFormat_getInt32(format, "stride", &stride_);
        AMediaFormat_getInt32(format, "slice-height", &rows_);
        AMediaFormat_delete(format);
        color_ = static_cast<ColorFormat>(color);
        // Some decoders give 0 here.
        stride_ = std::max(stride_, size_.width);
        rows_ = std::max(rows_, size_.height);
    }

    /**
     * Copy a picture to the target.
     * @param index   The buffer of the picture.
     * @param info    The position of the picture in the buffer.
     * @param target  Receives the picture.
     * @return False if the format is not known.
     */
    bool copy(std::size_t index, const AMediaCodecBufferInfo& info, const VideoTarget& target) {
        std::size_t room = 0;
        const std::uint8_t* const buffer = AMediaCodec_getOutputBuffer(codec_, index, &room);
        const auto luma = static_cast<std::size_t>(stride_) * static_cast<std::size_t>(rows_);
        // The last row of the color values can be shorter.
        const auto start = static_cast<std::size_t>(info.offset);
        const std::size_t needed = luma + luma / 2 - static_cast<std::size_t>(stride_ - size_.width);
        if (buffer == nullptr || stride_ == 0 || room < start || room - start < needed) return false;
        const std::uint8_t* const data = buffer + start;
        const std::uint8_t* chroma = data + luma;
        if (color_ == ColorFormat::Planar) {
            chroma = joinColors(chroma);
        } else if (color_ != ColorFormat::SemiPlanar) {
            return false;
        }
        fromNv12({data, chroma, stride_}, colors_, target.pixels, target.stride, target.size);
        return true;
    }

    /**
     * Put the two color values of each place together, as in NV12.
     * @param planes  The plane of the first value, and then the plane of the second value.
     * @return The joined values. They stay until the next call.
     */
    const std::uint8_t* joinColors(const std::uint8_t* planes) {
        const std::ptrdiff_t stride = stride_ / 2;
        const std::ptrdiff_t rows = rows_ / 2;
        joined_.resize(static_cast<std::size_t>(stride_) * static_cast<std::size_t>(rows));
        for (std::ptrdiff_t y = 0; y < size_.height / 2; ++y) {
            const std::uint8_t* const first = planes + y * stride;
            const std::uint8_t* const second = first + rows * stride;
            std::uint8_t* const to = joined_.data() + y * stride_;
            for (std::ptrdiff_t x = 0; x < size_.width / 2; ++x) {
                to[2 * x] = first[x];
                to[2 * x + 1] = second[x];
            }
        }
        return joined_.data();
    }

    Size size_;
    ColorRule colors_;
    AMediaCodec* codec_ = nullptr;  ///< Null if the decoder did not start.
    std::int64_t time_ = 0;  ///< The time of the last frame, in microseconds.
    ColorFormat color_{};
    std::int32_t stride_ = 0;
    std::int32_t rows_ = 0;
    std::vector<std::uint8_t> joined_;
};

/** The functions of MediaCodec. */
class AndroidCodec final : public VideoCodec {
public:
    std::unique_ptr<VideoEncoder> makeEncoder(const VideoFormat&) const override { return nullptr; }
    std::unique_ptr<VideoDecoder> makeDecoder(Size size) const override {
        auto decoder = std::make_unique<Decoder>(size);
        return decoder->working() ? std::move(decoder) : nullptr;
    }
    bool canDecode() const override { return true; }
};

}  // namespace

const VideoCodec* systemCodec() {
    static const AndroidCodec codec;
    return &codec;
}

}  // namespace solidvnc::video
