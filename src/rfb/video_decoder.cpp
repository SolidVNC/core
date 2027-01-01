// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <algorithm>

#include "decoder.h"
#include "h264.h"
#include "solidvnc/base/error.h"
#include "solidvnc/rfb/encodings.h"
#include "video_rectangle.h"

namespace solidvnc::rfb {
namespace {

constexpr std::uint32_t kMaxLength = 16 * 1024 * 1024;
constexpr std::size_t kMaxContexts = 8;

/** Reads the Open H.264 encoding. Each rectangle has a video of its own. */
class H264Decoder final : public DecoderFor<encoding::kH264> {
public:
    /**
     * Make the decoder.
     * @param codec  Makes the decoders of the videos.
     */
    explicit H264Decoder(const video::VideoCodec& codec) : codec_(codec) {}

    void decode(ByteReader& reader, const Rect& area, Framebuffer& picture) override {
        const std::uint32_t length = reader.u32();
        const std::uint32_t flags = reader.u32();
        if (length > kMaxLength) throw LimitError("A frame of the video is too large.");
        if (!usable_) return reader.skip(length);
        data_.resize(length);
        reader.read(data_);
        if ((flags & kResetAllContexts) != 0) contexts_.clear();
        if ((flags & kResetContext) != 0) {
            std::erase_if(contexts_, [&](const Context& context) { return context.area == area; });
        }
        for (const std::span<const std::uint8_t> frame : video::frames(data_)) {
            if (usable_) usable_ = decodeFrame(frame, area, picture);
        }
        if (!usable_) contexts_.clear();
    }

    bool usable() const noexcept override { return usable_; }

private:
    /** The video of one rectangle. */
    struct Context {
        Rect area;
        Size size;  ///< The size of the video. It can be larger than the rectangle.
        std::unique_ptr<video::VideoDecoder> decoder;
    };

    /**
     * Decode one frame.
     * @param frame    The frame.
     * @param area     The rectangle.
     * @param picture  The picture.
     * @return False if the computer cannot decode it.
     */
    bool decodeFrame(std::span<const std::uint8_t> frame, const Rect& area, Framebuffer& picture) {
        auto context = std::ranges::find(contexts_, area, &Context::area);
        for (const video::Unit& unit : video::units(frame)) {
            if (unit.type != video::UnitType::Sequence) continue;
            const std::optional<video::Sequence> sequence = video::readSequence(unit.data);
            if (!sequence) throw ProtocolError("The video of the server is not correct.");
            if (context != contexts_.end() && context->size == sequence->size) continue;
            checkSize(sequence->size, area);
            if (context == contexts_.end()) {
                if (contexts_.size() == kMaxContexts) contexts_.erase(contexts_.begin());
                context = contexts_.insert(contexts_.end(), {area, {}, nullptr});
            }
            context->size = sequence->size;
            context->decoder.reset();
            context->decoder = codec_.makeDecoder(sequence->size);
        }
        // A video must start with its size.
        if (context == contexts_.end() || !context->decoder) return false;
        return context->decoder->decode(
            frame, {picture.row(area.y) + area.x, picture.size().width, {area.width, area.height}});
    }

    /**
     * Refuse a video that does not agree with its rectangle.
     * @param size  The size of the video.
     * @param area  The rectangle.
     */
    static void checkSize(Size size, const Rect& area) {
        constexpr int kMaxMore = 256;  // The encoders can add some pixels.
        if (size.width < area.width || size.height < area.height) {
            throw ProtocolError("The video is smaller than its rectangle.");
        }
        if (size.width > area.width + kMaxMore || size.height > area.height + kMaxMore) {
            throw LimitError("The video is much larger than its rectangle.");
        }
    }

    const video::VideoCodec& codec_;
    std::vector<Context> contexts_;  ///< The oldest video is the first one.
    std::vector<std::uint8_t> data_;
    bool usable_ = true;
};

}  // namespace

std::unique_ptr<Decoder> makeVideoDecoder(const video::VideoCodec& codec) {
    return std::make_unique<H264Decoder>(codec);
}

}  // namespace solidvnc::rfb
