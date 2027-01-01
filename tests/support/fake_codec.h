// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>

#include "solidvnc/video/video_codec.h"

namespace solidvnc::test {

/** Writes bits, with the most important bit first. */
class BitWriter {
public:
    /**
     * Add a number.
     * @param value  The number.
     * @param count  The number of bits.
     */
    BitWriter& bits(std::uint32_t value, int count) {
        for (int i = count - 1; i >= 0; --i) {
            if (used_ % 8 == 0) bytes_.push_back(0);
            bytes_.back() = static_cast<std::uint8_t>(bytes_.back() | (value >> i & 1U) << (7 - used_ % 8));
            ++used_;
        }
        return *this;
    }

    /**
     * Add a number with a variable length (ue).
     * @param value  The number.
     */
    BitWriter& number(std::uint32_t value) {
        int length = 0;
        while ((value + 1) >> (length + 1) != 0) ++length;
        return bits(0, length).bits(value + 1, length + 1);
    }

    /** End the data, and get it with the protection of the start codes. */
    std::vector<std::uint8_t> finish() {
        bits(1, 1);
        std::vector<std::uint8_t> result;
        int zeros = 0;
        for (const std::uint8_t byte : bytes_) {
            if (zeros == 2 && byte <= 3) {
                result.push_back(3);
                zeros = 0;
            }
            result.push_back(byte);
            zeros = byte == 0 ? zeros + 1 : 0;
        }
        return result;
    }

private:
    std::vector<std::uint8_t> bytes_;
    int used_ = 0;
};

/**
 * Make a sequence unit for the baseline profile, with its start code.
 * @param size  The size of the video. Each side is an even number.
 */
inline std::vector<std::uint8_t> sequenceUnit(Size size) {
    const auto blocks = [](int side) { return static_cast<std::uint32_t>((side + 15) / 16); };
    const auto rest = [&](int side) { return blocks(side) * 8 - static_cast<std::uint32_t>(side) / 2; };
    BitWriter writer;
    writer.bits(66, 8).bits(0, 8).bits(40, 8).number(0).number(0).number(2).number(1).bits(0, 1);
    writer.number(blocks(size.width) - 1).number(blocks(size.height) - 1).bits(1, 1).bits(1, 1).bits(1, 1);
    writer.number(0).number(rest(size.width)).number(0).number(rest(size.height)).bits(0, 1);
    std::vector<std::uint8_t> unit{0, 0, 0, 1, 0x67};
    const std::vector<std::uint8_t> data = writer.finish();
    unit.insert(unit.end(), data.begin(), data.end());
    return unit;
}

/**
 * A codec for tests. It has the units of H.264, but the slices contain the
 * upper 4 bits of each color and the number of the frame.
 */
class FakeCodec final : public video::VideoCodec {
public:
    std::unique_ptr<video::VideoEncoder> makeEncoder(const video::VideoFormat& format) const override {
        if (!canEncode) return nullptr;
        ++encoders;
        return std::make_unique<Encoder>(*this, format.size);
    }
    std::unique_ptr<video::VideoDecoder> makeDecoder(Size size) const override {
        return std::make_unique<Decoder>(*this, size);
    }
    bool canDecode() const override { return true; }

    bool canEncode = true;
    std::atomic<int> framesToDecode{1'000'000};  ///< The decoder stops after this number of frames.
    mutable std::atomic<int> encoders{0};
    mutable std::atomic<int> decoded{0};

private:
    class Encoder final : public video::VideoEncoder {
    public:
        Encoder(const FakeCodec&, Size size) : size_(size) {}
        bool encode(const Pixel* pixels, std::ptrdiff_t stride, bool keyFrame,
                    std::vector<std::uint8_t>& out) override {
            if (keyFrame || count_ == 0) {
                out = sequenceUnit(size_);
                count_ = 0;
            }
            // The first bit after the type tells that a new picture starts.
            const std::uint8_t start[] = {0, 0, 1, static_cast<std::uint8_t>(count_ == 0 ? 0x65 : 0x41), 0x80,
                                          static_cast<std::uint8_t>(0x80 | count_++ % 100)};
            out.insert(out.end(), std::begin(start), std::end(start));
            for (int y = 0; y < size_.height; ++y) {
                for (int x = 0; x < size_.width; ++x) {
                    for (const int shift : {20, 12, 4}) {
                        out.push_back(static_cast<std::uint8_t>(0x40 | (pixels[y * stride + x] >> shift & 15)));
                    }
                }
            }
            return true;
        }
        void setBitRate(int) override {}

    private:
        Size size_;
        int count_ = 0;
    };

    class Decoder final : public video::VideoDecoder {
    public:
        Decoder(const FakeCodec& codec, Size size) : codec_(codec), size_(size) {}
        bool decode(std::span<const std::uint8_t> frame, const video::VideoTarget& target) override {
            const auto length = static_cast<std::size_t>(size_.area()) * 3;
            if (codec_.decoded >= codec_.framesToDecode || frame.size() < length + 1) return false;
            const std::uint8_t* data = frame.data() + frame.size() - length;
            if (data[-1] != (0x80 | count_++ % 100)) return false;  // A frame is missing.
            for (int y = 0; y < target.size.height; ++y) {
                for (int x = 0; x < target.size.width; ++x) {
                    const std::uint8_t* color = data + (y * size_.width + x) * 3;
                    target.pixels[y * target.stride + x] =
                        (color[0] & 15U) << 20 | (color[1] & 15U) << 12 | (color[2] & 15U) << 4;
                }
            }
            ++codec_.decoded;
            return true;
        }

    private:
        const FakeCodec& codec_;
        Size size_;
        int count_ = 0;
    };
};

}  // namespace solidvnc::test
