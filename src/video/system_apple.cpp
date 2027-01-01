// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The H.264 functions of macOS and iOS, with VideoToolbox.
#include <VideoToolbox/VideoToolbox.h>
#include <dlfcn.h>

#include <utility>
#include <vector>

#include "nv12.h"
#include "solidvnc/video/video_codec.h"

namespace solidvnc::video {
namespace {

constexpr std::uint8_t kStartCode[] = {0, 0, 0, 1};
constexpr int kLengthBytes = 4;  ///< VideoToolbox puts the length before each unit.

/**
 * The functions and the values that the system has from macOS 10.9. The headers
 * of clang-retro are older, thus the program looks for the names.
 */
struct Library {
    /** Get the library. */
    static const Library& get() {
        static const Library library;
        return library;
    }

    OSStatus (*getSet)(CMFormatDescriptionRef, std::size_t, const std::uint8_t**, std::size_t*, std::size_t*,
                       int*) = nullptr;
    OSStatus (*makeFormat)(CFAllocatorRef, std::size_t, const std::uint8_t* const*, const std::size_t*, int,
                           CMFormatDescriptionRef*) = nullptr;
    CFStringRef realTime = nullptr;
    CFStringRef baseline = nullptr;
    bool complete = false;

private:
    Library() {
        complete = load(getSet, "CMVideoFormatDescriptionGetH264ParameterSetAtIndex") &&
                   load(makeFormat, "CMVideoFormatDescriptionCreateFromH264ParameterSets") &&
                   load(realTime, "kVTCompressionPropertyKey_RealTime") &&
                   load(baseline, "kVTProfileLevel_H264_Baseline_AutoLevel");
    }

    /**
     * Find a function.
     * @param function  Receives the address.
     * @param name      The name.
     * @return False if the system does not have it.
     */
    template <class Result, class... Parameters>
    static bool load(Result (*&function)(Parameters...), const char* name) {
        function = reinterpret_cast<Result (*)(Parameters...)>(dlsym(RTLD_DEFAULT, name));
        return function != nullptr;
    }

    /**
     * Find a constant text.
     * @param value  Receives the text.
     * @param name   The name.
     * @return False if the system does not have it.
     */
    static bool load(CFStringRef& value, const char* name) {
        const void* const address = dlsym(RTLD_DEFAULT, name);
        if (address != nullptr) value = *static_cast<const CFStringRef*>(address);
        return address != nullptr;
    }
};

/**
 * Keeps one object of Core Foundation.
 * @tparam Type  The reference type.
 */
template <class Type>
class Owned {
public:
    /**
     * Take an object.
     * @param object  The object, or null. This object releases it.
     */
    explicit Owned(Type object = nullptr) : object_(object) {}
    ~Owned() { reset(); }
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;

    /** Release the object. */
    void reset() {
        if (object_ != nullptr) CFRelease(std::exchange(object_, nullptr));
    }

    /** Release the object, and get the place for a new one. */
    Type* out() {
        reset();
        return &object_;
    }

    Type get() const noexcept { return object_; }

    /** Get the object. The caller must release it. */
    Type release() noexcept { return std::exchange(object_, nullptr); }

private:
    Type object_;
};

/**
 * Make a number object.
 * @param value  The number.
 */
CFNumberRef makeNumber(int value) { return CFNumberCreate(nullptr, kCFNumberIntType, &value); }

/**
 * Make a list with one property.
 * @param name   The name.
 * @param value  The value.
 */
CFDictionaryRef makeProperties(CFStringRef name, CFTypeRef value) {
    const void* names[] = {name};
    const void* values[] = {value};
    return CFDictionaryCreate(nullptr, names, values, 1, &kCFTypeDictionaryKeyCallBacks,
                              &kCFTypeDictionaryValueCallBacks);
}

/** The format of all pictures. SolidVNC does the color change, because VideoToolbox did not use the correct matrix. */
constexpr OSType kFormat = '420v';  // Old SDKs do not have the name kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange.

/** Gives the pixels of a picture in NV12 format while it exists. */
class Locked {
public:
    /**
     * Lock a picture.
     * @param picture  The picture.
     * @param flags    kReadOnly, or 0 to write.
     */
    Locked(CVPixelBufferRef picture, unsigned flags) : picture_(picture), flags_(flags) {
        if (call(&CVPixelBufferLockBaseAddress) != kCVReturnSuccess) return;
        locked_ = true;
        if (CVPixelBufferGetPlaneCount(picture) != 2) return;
        parts.luma = static_cast<std::uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(picture, 0));
        parts.chroma = static_cast<std::uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(picture, 1));
        parts.stride = static_cast<std::ptrdiff_t>(CVPixelBufferGetBytesPerRowOfPlane(picture, 0));
        parts.chromaStride = static_cast<std::ptrdiff_t>(CVPixelBufferGetBytesPerRowOfPlane(picture, 1));
    }
    ~Locked() {
        if (locked_) call(&CVPixelBufferUnlockBaseAddress);
    }
    Locked(const Locked&) = delete;
    Locked& operator=(const Locked&) = delete;

    static constexpr unsigned kReadOnly = 1;

    Nv12<std::uint8_t> parts;  ///< The pointers are null if there is an error.

private:
    /**
     * Lock or unlock the picture.
     * @tparam Flags    The type of the flags. It is different in old headers.
     * @param function  The function of the system.
     */
    template <class Flags>
    CVReturn call(CVReturn (*function)(CVPixelBufferRef, Flags)) const {
        return function(picture_, static_cast<Flags>(flags_));
    }

    CVPixelBufferRef picture_;
    unsigned flags_;
    bool locked_ = false;
};

/** Encodes with VideoToolbox. */
class Encoder final : public VideoEncoder {
public:
    /**
     * Make the encoder. Call working() before you use it.
     * @param format  The properties of the video.
     */
    explicit Encoder(const VideoFormat& format) : size_(format.size), colors_(usualColors(format.size)) {
        if (VTCompressionSessionCreate(nullptr, size_.width, size_.height, kCMVideoCodecType_H264, nullptr, nullptr,
                                       nullptr, &Encoder::receive, this, &session_) != noErr) {
            session_ = nullptr;
            return;
        }
        set(Library::get().realTime, kCFBooleanTrue);
        set(kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse);
        set(kVTCompressionPropertyKey_ProfileLevel, Library::get().baseline);
        set(kVTCompressionPropertyKey_YCbCrMatrix, colors_.matrix == ColorMatrix::Bt709
                                                       ? kCVImageBufferYCbCrMatrix_ITU_R_709_2
                                                       : kCVImageBufferYCbCrMatrix_ITU_R_601_4);
        const Owned<CFNumberRef> frames(makeNumber(format.framesPerSecond));
        const Owned<CFNumberRef> distance(makeNumber(1024));
        setBitRate(format.bitRate);
        set(kVTCompressionPropertyKey_ExpectedFrameRate, frames.get());
        set(kVTCompressionPropertyKey_MaxKeyFrameInterval, distance.get());
    }

    ~Encoder() override {
        if (session_ == nullptr) return;
        VTCompressionSessionInvalidate(session_);
        CFRelease(session_);
    }

    /** Tell if the system accepted the format. */
    bool working() const noexcept { return session_ != nullptr; }

    bool encode(const Pixel* pixels, std::ptrdiff_t stride, bool keyFrame, std::vector<std::uint8_t>& out) override {
        Owned<CVPixelBufferRef> picture;
        if (CVPixelBufferCreate(nullptr, static_cast<std::size_t>(size_.width), static_cast<std::size_t>(size_.height),
                                kFormat, nullptr, picture.out()) != kCVReturnSuccess) {
            return false;
        }
        {
            const Locked target(picture.get(), 0);
            if (target.parts.chroma == nullptr) return false;
            toNv12(pixels, stride, size_, colors_, target.parts);
        }
        const Owned<CFDictionaryRef> options(
            keyFrame ? makeProperties(kVTEncodeFrameOptionKey_ForceKeyFrame, kCFBooleanTrue) : nullptr);
        frame_.clear();
        const CMTime time = CMTimeMake(count_++, 30);
        if (VTCompressionSessionEncodeFrame(session_, picture.get(), time, kCMTimeInvalid, options.get(), nullptr,
                                            nullptr) != noErr ||
            VTCompressionSessionCompleteFrames(session_, kCMTimeInvalid) != noErr) {
            return false;
        }
        out.insert(out.end(), frame_.begin(), frame_.end());
        return !frame_.empty();
    }

    void setBitRate(int bitRate) override {
        const Owned<CFNumberRef> rate(makeNumber(bitRate));
        set(kVTCompressionPropertyKey_AverageBitRate, rate.get());
    }

private:
    /**
     * Change a setting. An encoder without the setting ignores it.
     * @param name   The name.
     * @param value  The value.
     */
    void set(CFStringRef name, CFTypeRef value) { VTSessionSetProperty(session_, name, value); }

    /**
     * Receive a frame. VideoToolbox calls this function before the end of encode().
     * @param self    The encoder.
     * @param status  The result.
     * @param sample  The frame, or null.
     */
    static void receive(void* self, void*, OSStatus status, VTEncodeInfoFlags, CMSampleBufferRef sample) {
        if (status == noErr && sample != nullptr) static_cast<Encoder*>(self)->append(sample);
    }

    /**
     * Change a frame to the format with start codes.
     * @param sample  The frame.
     */
    void append(CMSampleBufferRef sample) {
        const CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sample);
        if (block == nullptr) return;
        std::vector<std::uint8_t> data(CMBlockBufferGetDataLength(block));
        if (CMBlockBufferCopyDataBytes(block, 0, data.size(), data.data()) != noErr) return;
        std::vector<std::span<const std::uint8_t>> list;
        bool key = false;
        std::size_t position = 0;
        while (data.size() - position > kLengthBytes) {
            std::size_t length = 0;
            for (int i = 0; i < kLengthBytes; ++i) length = length << 8 | data[position++];
            if (length == 0 || length > data.size() - position) return;
            list.emplace_back(data.data() + position, length);
            key = key || static_cast<UnitType>(data[position] & 31) == UnitType::KeySlice;
            position += length;
        }
        if (key) appendSets(CMSampleBufferGetFormatDescription(sample));
        for (const std::span<const std::uint8_t> unit : list) appendUnit(unit);
    }

    /**
     * Add the sequence unit and the picture unit.
     * @param format  The format of the frame.
     */
    void appendSets(CMFormatDescriptionRef format) {
        std::size_t count = 2;
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint8_t* unit = nullptr;
            std::size_t length = 0;
            if (Library::get().getSet(format, i, &unit, &length, &count, nullptr) != noErr) return;
            appendUnit({unit, length});
        }
    }

    /**
     * Add one unit with a start code.
     * @param unit  The unit.
     */
    void appendUnit(std::span<const std::uint8_t> unit) {
        frame_.insert(frame_.end(), std::begin(kStartCode), std::end(kStartCode));
        frame_.insert(frame_.end(), unit.begin(), unit.end());
    }

    Size size_;
    ColorRule colors_;
    VTCompressionSessionRef session_ = nullptr;
    std::vector<std::uint8_t> frame_;
    std::int64_t count_ = 0;
};

/** Decodes with VideoToolbox. */
class Decoder final : public VideoDecoder {
public:
    ~Decoder() override { close(); }

    bool decode(std::span<const std::uint8_t> frame, const VideoTarget& target) override {
        std::span<const std::uint8_t> sequence, picture;
        std::vector<std::uint8_t> data;
        for (const Unit& unit : units(frame)) {
            if (unit.type == UnitType::Sequence) sequence = unit.data;
            if (unit.type == UnitType::Picture) picture = unit.data;
            if (!unit.hasPixels()) continue;
            for (int shift = 8 * (kLengthBytes - 1); shift >= 0; shift -= 8) {
                data.push_back(static_cast<std::uint8_t>(unit.data.size() >> shift));
            }
            data.insert(data.end(), unit.data.begin(), unit.data.end());
        }
        if (const std::optional<Sequence> values = readSequence(sequence)) {
            // VideoToolbox changes the range of the values to kFormat, but not the matrix.
            colors_ = {values->colors.matrix, false};
        }
        const bool isStart = !sequence.empty() && !picture.empty();
        if ((!isStart || open(sequence, picture)) && decodeUnits(data, target)) return true;
        // On some computers, the decoder of the hardware fails at the start of a
        // video. Then the decoder without hardware must do the work.
        if (!isStart || !hardware_) return false;
        hardware_ = false;
        close();
        return open(sequence, picture) && decodeUnits(data, target);
    }

private:
    /**
     * Decode the units of a frame.
     * @param data    The units that have pixels, with their lengths.
     * @param target  Receives the picture.
     */
    bool decodeUnits(std::vector<std::uint8_t>& data, const VideoTarget& target) {
        if (session_ == nullptr || data.empty()) return false;
        Owned<CMBlockBufferRef> block;
        Owned<CMSampleBufferRef> sample;
        const std::size_t length = data.size();
        if (CMBlockBufferCreateWithMemoryBlock(nullptr, data.data(), length, kCFAllocatorNull, nullptr, 0, length, 0,
                                               block.out()) != noErr ||
            CMSampleBufferCreate(nullptr, block.get(), true, nullptr, nullptr, format_.get(), 1, 0, nullptr, 1, &length,
                                 sample.out()) != noErr) {
            return false;
        }
        target_ = &target;
        done_ = false;
        // Without flags, the function calls receive() before its end.
        const OSStatus status = VTDecompressionSessionDecodeFrame(session_, sample.get(), 0, nullptr, nullptr);
        target_ = nullptr;
        return status == noErr && done_;
    }

    /**
     * Start a session, if the units are new.
     * @param sequence  The sequence unit.
     * @param picture   The picture unit.
     * @return False if the system cannot decode the video.
     */
    bool open(std::span<const std::uint8_t> sequence, std::span<const std::uint8_t> picture) {
        const std::uint8_t* const sets[] = {sequence.data(), picture.data()};
        const std::size_t sizes[] = {sequence.size(), picture.size()};
        Owned<CMFormatDescriptionRef> format;
        if (Library::get().makeFormat(nullptr, 2, sets, sizes, kLengthBytes, format.out()) != noErr) return false;
        if (session_ != nullptr && CMFormatDescriptionEqual(format.get(), format_.get())) return true;
        close();
        *format_.out() = format.release();
        const Owned<CFNumberRef> type(makeNumber(static_cast<int>(kFormat)));
        const Owned<CFDictionaryRef> output(makeProperties(kCVPixelBufferPixelFormatTypeKey, type.get()));
        // This is kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder. Old systems ignore it.
        const Owned<CFDictionaryRef> decoder(makeProperties(CFSTR("EnableHardwareAcceleratedVideoDecoder"),
                                                            hardware_ ? kCFBooleanTrue : kCFBooleanFalse));
        const VTDecompressionOutputCallbackRecord callback{&Decoder::receive, this};
        if (VTDecompressionSessionCreate(nullptr, format_.get(), decoder.get(), output.get(), &callback, &session_) !=
            noErr) {
            session_ = nullptr;
            return false;
        }
        return true;
    }

    /** End the session. */
    void close() {
        if (session_ == nullptr) return;
        VTDecompressionSessionInvalidate(session_);
        CFRelease(std::exchange(session_, nullptr));
    }

    /**
     * Receive a picture. VideoToolbox calls this function.
     * @param self     The decoder.
     * @param status   The result.
     * @param picture  The picture, or null.
     */
    static void receive(void* self, void*, OSStatus status, VTDecodeInfoFlags, CVImageBufferRef picture, CMTime,
                        CMTime) {
        if (status == noErr && picture != nullptr) static_cast<Decoder*>(self)->copy(picture);
    }

    /**
     * Copy a picture to the target.
     * @param picture  The picture.
     */
    void copy(CVPixelBufferRef picture) {
        const VideoTarget* const target = target_;
        if (target == nullptr || CVPixelBufferGetWidth(picture) < static_cast<std::size_t>(target->size.width) ||
            CVPixelBufferGetHeight(picture) < static_cast<std::size_t>(target->size.height)) {
            return;
        }
        const Locked source(picture, Locked::kReadOnly);
        const auto& [luma, chroma, stride, chromaStride] = source.parts;
        if (chroma == nullptr) return;
        fromNv12({luma, chroma, stride, chromaStride}, colors_, target->pixels, target->stride, target->size);
        done_ = true;
    }

    ColorRule colors_;
    Owned<CMFormatDescriptionRef> format_;
    VTDecompressionSessionRef session_ = nullptr;
    bool hardware_ = true;  ///< Let the system use the decoder of the hardware.
    const VideoTarget* target_ = nullptr;  ///< The destination while decode() operates.
    bool done_ = false;
};

/** The functions of VideoToolbox. */
class AppleCodec final : public VideoCodec {
public:
    std::unique_ptr<VideoEncoder> makeEncoder(const VideoFormat& format) const override {
        // The first session shows if the system can encode this video.
        const std::vector<Pixel> black(static_cast<std::size_t>(format.size.area()));
        std::vector<std::uint8_t> out;
        auto encoder = std::make_unique<Encoder>(format);
        if (!encoder->working() || !encoder->encode(black.data(), format.size.width, true, out)) return nullptr;
        return encoder;
    }
    std::unique_ptr<VideoDecoder> makeDecoder(Size) const override { return std::make_unique<Decoder>(); }
    bool canDecode() const override { return true; }
};

}  // namespace

const VideoCodec* systemCodec() {
    static const AppleCodec codec;
    return Library::get().complete ? &codec : nullptr;
}

}  // namespace solidvnc::video
