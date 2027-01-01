// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The H.264 functions of Windows 7 and later, with Media Foundation. Older
// systems do not have it, thus the program loads the functions at the first use.
#undef WINVER
#undef _WIN32_WINNT
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>

#include <initguid.h>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <icodecapi.h>

#include <algorithm>
#include <chrono>
#include <thread>
#include <utility>

#include "nv12.h"
#include "solidvnc/video/video_codec.h"

namespace solidvnc::video {
namespace {

// The settings of the encoders and the decoders (codecapi.h).
constexpr GUID kRateControl{0x1C0608E9, 0x370C, 0x4710, {0x8A, 0x58, 0xCB, 0x61, 0x81, 0xC4, 0x24, 0x23}};
constexpr GUID kMeanBitRate{0xF7222374, 0x2144, 0x4815, {0xB5, 0x50, 0xA3, 0x7F, 0x8E, 0x12, 0xEE, 0x52}};
constexpr GUID kKeyFrame{0x398C1B98, 0x8353, 0x475A, {0x9E, 0xF2, 0x8F, 0x26, 0x5D, 0x26, 0x03, 0x45}};
constexpr GUID kPicturesB{0x8D390AAC, 0xDC5C, 0x4200, {0xB5, 0x7F, 0x81, 0x4D, 0x04, 0xBA, 0xBA, 0xB2}};
constexpr GUID kKeyFrameDistance{0x95F31B26, 0x95A4, 0x41AA, {0x93, 0x03, 0x24, 0x6A, 0x7F, 0xC6, 0xEE, 0xF1}};
constexpr GUID kLowLatency{0x9C27891A, 0xED7A, 0x40E1, {0x88, 0xE8, 0xB2, 0x27, 0x27, 0xA0, 0x24, 0xEE}};

constexpr LONGLONG kSecond = 10'000'000;  ///< The time values use 100 ns.

/** The functions of Media Foundation. */
struct Library {
    /** Get the library. Its functions are null if this version of Windows has none. */
    static const Library& get() {
        static const Library library;
        return library;
    }

    decltype(&MFStartup) start = nullptr;
    decltype(&MFTEnumEx) find = nullptr;
    decltype(&MFCreateMediaType) makeType = nullptr;
    decltype(&MFCreateSample) makeSample = nullptr;
    decltype(&MFCreateMemoryBuffer) makeBuffer = nullptr;
    decltype(&CoInitializeEx) startCom = nullptr;
    decltype(&CoTaskMemFree) release = nullptr;
    bool complete = false;

private:
    Library() {
        const HMODULE media = LoadLibraryA("mfplat.dll");
        const HMODULE com = LoadLibraryA("ole32.dll");
        if (media == nullptr || com == nullptr) return;
        if (!load(media, start, "MFStartup") || !load(media, find, "MFTEnumEx") ||
            !load(media, makeType, "MFCreateMediaType") || !load(media, makeSample, "MFCreateSample") ||
            !load(media, makeBuffer, "MFCreateMemoryBuffer") || !load(com, startCom, "CoInitializeEx") ||
            !load(com, release, "CoTaskMemFree")) {
            return;
        }
        // COM stays in use while this thread lives. Thus the other threads can use
        // the objects, and the library does not change how they use COM.
        const HANDLE ready = CreateEventA(nullptr, TRUE, FALSE, nullptr);
        if (ready == nullptr) return;
        std::thread([this, ready] {
            complete = SUCCEEDED(startCom(nullptr, COINIT_MULTITHREADED)) &&
                       SUCCEEDED(start(MF_VERSION, MFSTARTUP_LITE));
            SetEvent(ready);
            Sleep(INFINITE);
        }).detach();
        WaitForSingleObject(ready, INFINITE);
        CloseHandle(ready);
    }

    /**
     * Find a function.
     * @param library   The library.
     * @param function  Receives the address.
     * @param name      The name.
     * @return False if Windows does not have it.
     */
    template <class Function>
    static bool load(HMODULE library, Function& function, const char* name) {
        function = reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(library, name)));
        return function != nullptr;
    }
};

/**
 * Keeps one COM object.
 * @tparam Interface  The interface of the object.
 */
template <class Interface>
class Com {
public:
    Com() = default;
    ~Com() { reset(); }
    Com(Com&& other) noexcept : object_(std::exchange(other.object_, nullptr)) {}
    Com& operator=(Com&& other) noexcept {
        std::swap(object_, other.object_);
        return *this;
    }

    /** Release the object, and get the place for a new one. */
    Interface** out() {
        reset();
        return &object_;
    }

    /** Release the object. */
    void reset() {
        if (object_ != nullptr) std::exchange(object_, nullptr)->Release();
    }

    /**
     * Get a different interface of the object.
     * @tparam Other  The interface.
     * @return The object. It is empty if the object does not have the interface.
     */
    template <class Other>
    Com<Other> as() const {
        Com<Other> other;
        if (object_ != nullptr) object_->QueryInterface(__uuidof(Other), reinterpret_cast<void**>(other.out()));
        return other;
    }

    Interface* get() const noexcept { return object_; }
    Interface* operator->() const noexcept { return object_; }
    explicit operator bool() const noexcept { return object_ != nullptr; }

private:
    Interface* object_ = nullptr;
};

/**
 * Put two numbers in one value, as the attributes need it.
 * @param high  The first number.
 * @param low   The second number.
 */
constexpr UINT64 pair(int high, int low) { return static_cast<UINT64>(high) << 32 | static_cast<UINT32>(low); }

/** Gives the contents of a buffer while it exists. */
class Locked {
public:
    /**
     * Lock a buffer.
     * @param buffer  The buffer.
     */
    explicit Locked(IMFMediaBuffer& buffer) : buffer_(buffer) {
        if (FAILED(buffer.Lock(&data, nullptr, &size))) data = nullptr;
    }
    ~Locked() {
        if (data != nullptr) buffer_.Unlock();
    }
    Locked(const Locked&) = delete;
    Locked& operator=(const Locked&) = delete;

    BYTE* data = nullptr;
    DWORD size = 0;

private:
    IMFMediaBuffer& buffer_;
};

/** An encoder or a decoder of Windows (MFT). It gives one result for each input. */
class Transform {
public:
    /**
     * Use an object of Windows. The caller must set its types, and then call start().
     * @param object  The object.
     */
    explicit Transform(Com<IMFTransform> object) : transform_(std::move(object)) {
        Com<IMFAttributes> attributes;
        if (FAILED(transform_->GetAttributes(attributes.out())) || !attributes) return;
        UINT32 async = FALSE;
        attributes->GetUINT32(MF_TRANSFORM_ASYNC, &async);
        if (async != FALSE) {
            attributes->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
            events_ = transform_.as<IMFMediaEventGenerator>();
        }
        attributes->SetUINT32(MF_LOW_LATENCY, TRUE);
    }

    /** Get the object. */
    IMFTransform& object() const noexcept { return *transform_.get(); }

    /**
     * Change a setting. Not all versions of Windows have all settings.
     * @param name   The setting.
     * @param value  The value.
     */
    void set(const GUID& name, ULONG value) {
        const Com<ICodecAPI> settings = transform_.as<ICodecAPI>();
        if (!settings) return;
        VARIANT variant{};
        variant.vt = VT_UI4;
        variant.ulVal = value;
        if (SUCCEEDED(settings->SetValue(&name, &variant))) return;
        variant.vt = VT_BOOL;
        variant.boolVal = value != 0 ? VARIANT_TRUE : VARIANT_FALSE;
        settings->SetValue(&name, &variant);
    }

    /** Start the work, after the types are complete. */
    bool start() {
        transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        return SUCCEEDED(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
    }

    /**
     * Send data to the object, and wait for its result.
     * @param size         The number of bytes.
     * @param fill         Writes the input. Its parameter is the first byte.
     * @param read         Reads the result. Its parameters are the first byte and the size.
     * @param changeTypes  Selects the output type again. The result is false if this is not possible.
     * @return False if there is no result.
     */
    template <class Fill, class Read, class ChangeTypes>
    bool process(std::size_t size, Fill fill, Read read, ChangeTypes changeTypes) {
        const Library& library = Library::get();
        Com<IMFSample> sample;
        Com<IMFMediaBuffer> buffer;
        if (FAILED(library.makeSample(sample.out())) ||
            FAILED(library.makeBuffer(static_cast<DWORD>(size), buffer.out()))) {
            return false;
        }
        {
            const Locked locked(*buffer.get());
            if (locked.data == nullptr) return false;
            fill(locked.data);
        }
        buffer->SetCurrentLength(static_cast<DWORD>(size));
        sample->AddBuffer(buffer.get());
        sample->SetSampleTime(time_);
        sample->SetSampleDuration(kSecond / 30);
        time_ += kSecond / 30;
        if (!waitFor(METransformNeedInput) || FAILED(transform_->ProcessInput(0, sample.get(), 0))) return false;

        bool found = false;
        for (;;) {
            if (!waitFor(METransformHaveOutput)) return false;
            const HRESULT result = receive(read);
            if (result == MF_E_TRANSFORM_STREAM_CHANGE) {
                if (!changeTypes()) return false;
                continue;
            }
            if (result == MF_E_TRANSFORM_NEED_MORE_INPUT) return found;
            if (FAILED(result)) return false;
            found = true;
            if (events_) return true;
        }
    }

private:
    /**
     * Wait until an object with its own threads is ready. Other objects are always ready.
     * @param type  The event.
     */
    bool waitFor(MediaEventType type) {
        if (!events_) return true;
        int& ready = type == METransformNeedInput ? inputs_ : outputs_;
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (ready == 0) {
            Com<IMFMediaEvent> event;
            const HRESULT result = events_->GetEvent(MF_EVENT_FLAG_NO_WAIT, event.out());
            if (result == MF_E_NO_EVENTS_AVAILABLE) {
                if (std::chrono::steady_clock::now() > end) return false;
                Sleep(1);
                continue;
            }
            MediaEventType found = MEUnknown;
            if (FAILED(result) || FAILED(event->GetType(&found)) || found == MEError) return false;
            if (found == METransformNeedInput) ++inputs_;
            if (found == METransformHaveOutput) ++outputs_;
        }
        --ready;
        return true;
    }

    /**
     * Get one result.
     * @param read  Reads the result.
     */
    template <class Read>
    HRESULT receive(Read read) {
        const Library& library = Library::get();
        MFT_OUTPUT_STREAM_INFO info{};
        HRESULT result = transform_->GetOutputStreamInfo(0, &info);
        if (FAILED(result)) return result;
        Com<IMFSample> sample;
        if ((info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) == 0) {
            Com<IMFMediaBuffer> buffer;
            if (FAILED(result = library.makeSample(sample.out())) ||
                FAILED(result = library.makeBuffer(std::max<DWORD>(info.cbSize, 1), buffer.out())) ||
                FAILED(result = sample->AddBuffer(buffer.get()))) {
                return result;
            }
        }
        MFT_OUTPUT_DATA_BUFFER output{};
        output.pSample = sample.get();
        DWORD status = 0;
        result = transform_->ProcessOutput(0, 1, &output, &status);
        if (output.pEvents != nullptr) output.pEvents->Release();
        Com<IMFSample> provided;
        if (output.pSample != sample.get()) *provided.out() = output.pSample;
        if (FAILED(result)) return result;
        if (output.pSample == nullptr) return E_UNEXPECTED;
        Com<IMFMediaBuffer> all;
        if (FAILED(result = output.pSample->ConvertToContiguousBuffer(all.out()))) return result;
        const Locked locked(*all.get());
        return locked.data != nullptr && read(locked.data, locked.size) ? S_OK : E_FAIL;
    }

    Com<IMFTransform> transform_;
    Com<IMFMediaEventGenerator> events_;  ///< Only for an object with its own threads.
    int inputs_ = 0;                      ///< The number of inputs that the object permits now.
    int outputs_ = 0;                     ///< The number of results that are ready.
    LONGLONG time_ = 0;
};

/**
 * Find the encoders or the decoders of Windows.
 * @param category  The encoders or the decoders.
 * @param flags     The types of the objects.
 * @param use       Receives one object after the other. True ends the search.
 * @return True if use() gave true.
 */
template <class Use>
bool findTransforms(const GUID& category, UINT32 flags, Use use) {
    const Library& library = Library::get();
    const MFT_REGISTER_TYPE_INFO h264{MFMediaType_Video, MFVideoFormat_H264};
    const bool encode = category == MFT_CATEGORY_VIDEO_ENCODER;
    IMFActivate** list = nullptr;
    UINT32 count = 0;
    if (FAILED(library.find(category, flags | MFT_ENUM_FLAG_SORTANDFILTER, encode ? nullptr : &h264,
                            encode ? &h264 : nullptr, &list, &count))) {
        return false;
    }
    bool done = false;
    for (UINT32 i = 0; i < count; ++i) {
        Com<IMFActivate> item;
        *item.out() = list[i];
        done = done || use(*item.get());
    }
    library.release(list);
    return done;
}

/**
 * Make the description of a video.
 * @param subtype  The format.
 * @param size     The size.
 */
Com<IMFMediaType> makeType(const GUID& subtype, Size size) {
    Com<IMFMediaType> type;
    if (FAILED(Library::get().makeType(type.out()))) return type;
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, subtype);
    type->SetUINT64(MF_MT_FRAME_SIZE, pair(size.width, size.height));
    type->SetUINT64(MF_MT_PIXEL_ASPECT_RATIO, pair(1, 1));
    type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    return type;
}

/** Encodes with an object of Windows. */
class Encoder final : public VideoEncoder {
public:
    /**
     * Make the encoder. Call working() before you use it.
     * @param object  The object of Windows.
     * @param format  The properties of the video.
     */
    Encoder(Com<IMFTransform> object, const VideoFormat& format)
        : size_(format.size), colors_(usualColors(format.size)), transform_(std::move(object)) {
        constexpr ULONG kConstantRate = 0;
        transform_.set(kRateControl, kConstantRate);
        transform_.set(kLowLatency, 1);
        transform_.set(kPicturesB, 0);
        transform_.set(kKeyFrameDistance, 1024);

        const Com<IMFMediaType> output = makeType(MFVideoFormat_H264, size_);
        const Com<IMFMediaType> input = makeType(MFVideoFormat_NV12, size_);
        if (!output || !input) return;
        constexpr UINT32 kBaseline = 66;
        output->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(format.bitRate));
        output->SetUINT32(MF_MT_MPEG2_PROFILE, kBaseline);
        for (const Com<IMFMediaType>* type : {&output, &input}) {
            (*type)->SetUINT64(MF_MT_FRAME_RATE, pair(format.framesPerSecond, 1));
            (*type)->SetUINT32(MF_MT_YUV_MATRIX, colors_.matrix == ColorMatrix::Bt709 ? MFVideoTransferMatrix_BT709
                                                                                      : MFVideoTransferMatrix_BT601);
            (*type)->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        }
        // The encoders need the output type first.
        working_ = SUCCEEDED(transform_.object().SetOutputType(0, output.get(), 0)) &&
                   SUCCEEDED(transform_.object().SetInputType(0, input.get(), 0)) && transform_.start();
    }

    /** Tell if Windows accepted the format. */
    bool working() const noexcept { return working_; }

    bool encode(const Pixel* pixels, std::ptrdiff_t stride, bool keyFrame, std::vector<std::uint8_t>& out) override {
        if (keyFrame && !first_) transform_.set(kKeyFrame, 1);
        first_ = false;
        const auto area = static_cast<std::size_t>(size_.area());
        const std::size_t start = out.size();
        const bool good = transform_.process(
            area * 3 / 2,
            [&](BYTE* data) { toNv12(pixels, stride, size_, colors_, {data, data + area, size_.width}); },
            [&](const BYTE* data, DWORD size) {
                out.insert(out.end(), data, data + size);
                return true;
            },
            [] { return false; });
        return good && (!keyFrame || addSequence(out, start));
    }

    void setBitRate(int bitRate) override { transform_.set(kMeanBitRate, static_cast<ULONG>(bitRate)); }

private:
    /**
     * Put the sequence unit before a key frame, if the encoder did not do it.
     * @param out    The data.
     * @param start  The start of the frame.
     */
    bool addSequence(std::vector<std::uint8_t>& out, std::size_t start) {
        const auto list = units(std::span(out).subspan(start));
        if (std::ranges::find(list, UnitType::Sequence, &Unit::type) != list.end()) return true;
        Com<IMFMediaType> type;
        UINT32 size = 0;
        if (FAILED(transform_.object().GetOutputCurrentType(0, type.out())) ||
            FAILED(type->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &size))) {
            return false;
        }
        std::vector<std::uint8_t> header(size);
        if (FAILED(type->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, header.data(), size, nullptr))) return false;
        out.insert(out.begin() + static_cast<std::ptrdiff_t>(start), header.begin(), header.end());
        return true;
    }

    Size size_;
    ColorRule colors_;
    Transform transform_;
    bool working_ = false;
    bool first_ = true;
};

/** Decodes with an object of Windows. */
class Decoder final : public VideoDecoder {
public:
    /**
     * Make the decoder. Call working() before you use it.
     * @param object  The object of Windows.
     * @param size    The size of the video.
     */
    Decoder(Com<IMFTransform> object, Size size) : size_(size), colors_(usualColors(size)), transform_(std::move(object)) {
        transform_.set(kLowLatency, 1);
        const Com<IMFMediaType> input = makeType(MFVideoFormat_H264, size);
        working_ = input && SUCCEEDED(transform_.object().SetInputType(0, input.get(), 0)) && selectOutput() &&
                   transform_.start();
    }

    /** Tell if Windows accepted the format. */
    bool working() const noexcept { return working_; }

    bool decode(std::span<const std::uint8_t> frame, const VideoTarget& target) override {
        for (const Unit& unit : units(frame)) {
            if (unit.type != UnitType::Sequence) continue;
            if (const std::optional<Sequence> sequence = readSequence(unit.data)) colors_ = sequence->colors;
        }
        return transform_.process(
            frame.size(), [&](BYTE* data) { std::copy(frame.begin(), frame.end(), data); },
            [&](const BYTE* data, DWORD size) {
                const auto luma = static_cast<std::size_t>(stride_) * static_cast<std::size_t>(rows_);
                if (size < luma / 2 * 3 || stride_ < target.size.width || rows_ < target.size.height) return false;
                fromNv12({data, data + luma, stride_}, colors_, target.pixels, target.stride, target.size);
                return true;
            },
            [&] { return selectOutput(); });
    }

private:
    /** Select the NV12 format for the pictures, and read its size. */
    bool selectOutput() {
        Com<IMFMediaType> type;
        for (DWORD i = 0; SUCCEEDED(transform_.object().GetOutputAvailableType(0, i, type.out())); ++i) {
            GUID subtype{};
            if (FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) || subtype != MFVideoFormat_NV12) continue;
            UINT64 size = 0;
            if (FAILED(type->GetUINT64(MF_MT_FRAME_SIZE, &size))) return false;
            UINT32 stride = 0;
            if (FAILED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride))) stride = static_cast<UINT32>(size >> 32);
            stride_ = static_cast<std::int32_t>(stride);
            rows_ = static_cast<std::int32_t>(size & 0xFFFFFFFF);
            return stride_ >= size_.width && rows_ >= size_.height &&
                   SUCCEEDED(transform_.object().SetOutputType(0, type.get(), 0));
        }
        return false;
    }

    Size size_;
    ColorRule colors_;
    Transform transform_;
    std::ptrdiff_t stride_ = 0;  ///< The number of bytes in one row of the decoder.
    std::ptrdiff_t rows_ = 0;    ///< The number of rows. It can be more than the height of the video.
    bool working_ = false;
};

/** Selects the objects that operate on this computer. */
class WindowsCodec final : public VideoCodec {
public:
    std::unique_ptr<VideoEncoder> makeEncoder(const VideoFormat& format) const override {
        std::unique_ptr<VideoEncoder> result;
        const auto use = [&](IMFActivate& item) {
            auto test = activate<Encoder>(item, format);
            const std::vector<Pixel> black(static_cast<std::size_t>(format.size.area()));
            std::vector<std::uint8_t> out;
            if (!test || !test->encode(black.data(), format.size.width, true, out)) return false;
            // Windows 7 cannot make a second key frame, thus start again.
            test.reset();
            result = activate<Encoder>(item, format);
            return result != nullptr;
        };
        if (!findTransforms(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE, use)) {
            findTransforms(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_SYNCMFT, use);
        }
        return result;
    }

    std::unique_ptr<VideoDecoder> makeDecoder(Size size) const override {
        std::unique_ptr<VideoDecoder> result;
        findTransforms(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_SYNCMFT, [&](IMFActivate& item) {
            result = activate<Decoder>(item, size);
            return result != nullptr;
        });
        return result;
    }

    bool canDecode() const override {
        return findTransforms(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_SYNCMFT, [](IMFActivate&) { return true; });
    }

private:
    /**
     * Make one of our objects from an object of Windows.
     * @tparam Type    Encoder or Decoder.
     * @param item     The object that Windows found.
     * @param details  The format or the size.
     * @return The object, or null if it does not operate.
     */
    template <class Type, class Details>
    static std::unique_ptr<Type> activate(IMFActivate& item, const Details& details) {
        Com<IMFTransform> transform;
        if (FAILED(item.ActivateObject(__uuidof(IMFTransform), reinterpret_cast<void**>(transform.out())))) return nullptr;
        // A new object for the next call.
        item.DetachObject();
        auto object = std::make_unique<Type>(std::move(transform), details);
        return object->working() ? std::move(object) : nullptr;
    }
};

}  // namespace

const VideoCodec* systemCodec() {
    static const WindowsCodec codec;
    return Library::get().complete ? &codec : nullptr;
}

}  // namespace solidvnc::video
