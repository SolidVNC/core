// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The H.264 functions of Linux and BSD, through the GStreamer library of the
// system. The program loads the library only when it is there.
#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <utility>

#include "solidvnc/video/video_codec.h"

namespace solidvnc::video {
namespace {

constexpr int kStopped = 1;  ///< GST_STATE_NULL
constexpr int kPlaying = 4;  ///< GST_STATE_PLAYING
constexpr std::uint64_t kNoTime = ~std::uint64_t{0};

/** An object of the library. */
using Object = void*;

/** The functions of GStreamer. */
struct Library {
    /** Get the library. */
    static const Library& get() {
        static const Library library;
        return library;
    }

    int (*start)(int*, char***, Object*) = nullptr;
    Object (*makePipeline)(const char*, Object*) = nullptr;
    Object (*find)(Object, const char*) = nullptr;
    Object (*findPlugin)(const char*) = nullptr;
    int (*setState)(Object, int) = nullptr;
    int (*sendEvent)(Object, Object) = nullptr;
    void (*release)(Object) = nullptr;
    void (*releaseSample)(Object) = nullptr;
    Object (*makeBuffer)(Object, std::size_t, Object) = nullptr;
    std::size_t (*fillBuffer)(Object, std::size_t, const void*, std::size_t) = nullptr;
    std::size_t (*readBuffer)(Object, std::size_t, void*, std::size_t) = nullptr;
    std::size_t (*bufferSize)(Object) = nullptr;
    Object (*sampleBuffer)(Object) = nullptr;
    int (*push)(Object, Object) = nullptr;
    Object (*pull)(Object, std::uint64_t) = nullptr;
    Object (*keyFrameEvent)(std::uint64_t, int, unsigned) = nullptr;
    void (*releaseError)(Object) = nullptr;
    void (*setProperties)(Object, const char*, ...) = nullptr;
    bool complete = false;

private:
    Library() {
        void* const core = open("gstreamer");
        void* const app = core != nullptr ? open("gstapp") : nullptr;
        void* const video = app != nullptr ? open("gstvideo") : nullptr;
        complete = video != nullptr && load(core, start, "gst_init_check") &&
                   load(core, makePipeline, "gst_parse_launch") && load(core, find, "gst_bin_get_by_name") &&
                   load(core, findPlugin, "gst_element_factory_find") &&
                   load(core, setState, "gst_element_set_state") &&
                   load(core, sendEvent, "gst_element_send_event") && load(core, release, "gst_object_unref") &&
                   load(core, releaseSample, "gst_mini_object_unref") &&
                   load(core, makeBuffer, "gst_buffer_new_allocate") &&
                   load(core, fillBuffer, "gst_buffer_fill") && load(core, readBuffer, "gst_buffer_extract") &&
                   load(core, bufferSize, "gst_buffer_get_size") &&
                   load(core, sampleBuffer, "gst_sample_get_buffer") &&
                   load(app, push, "gst_app_src_push_buffer") && load(app, pull, "gst_app_sink_try_pull_sample") &&
                   load(video, keyFrameEvent, "gst_video_event_new_upstream_force_key_unit") &&
                   // GLib is a part of the libraries above.
                   load(core, releaseError, "g_error_free") && load(core, setProperties, "g_object_set") && start(nullptr, nullptr, nullptr) != 0;
    }

    /**
     * Load a library. It stays open, because it can have its own threads.
     * @param name  The name.
     */
    static void* open(const std::string& name) {
        return dlopen(("lib" + name + "-1.0.so.0").c_str(), RTLD_NOW | RTLD_LOCAL);
    }

    /**
     * Find a function.
     * @param library   The library.
     * @param function  Receives the address.
     * @param name      The name.
     * @return False if the library does not have it.
     */
    template <class Function>
    static bool load(void* library, Function& function, const char* name) {
        function = reinterpret_cast<Function>(dlsym(library, name));
        return function != nullptr;
    }
};

/** A chain of GStreamer elements that gives one result for each input. */
class Pipeline {
public:
    /**
     * Make the chain. Call working() before you use it.
     * @param input     The format of the input.
     * @param elements  The elements between the input and the output.
     */
    Pipeline(const std::string& input, const std::string& elements) {
        const std::string text = "appsrc name=in is-live=true do-timestamp=true format=time caps=\"" + input +
                                 "\" ! " + elements + " ! appsink name=out sync=false max-buffers=4";
        Object error = nullptr;
        pipeline_ = library_.makePipeline(text.c_str(), &error);
        if (error != nullptr) {
            library_.releaseError(error);
            return;
        }
        if (pipeline_ == nullptr) return;
        source_ = library_.find(pipeline_, "in");
        sink_ = library_.find(pipeline_, "out");
        working_ = library_.setState(pipeline_, kPlaying) != 0;
    }

    ~Pipeline() {
        if (pipeline_ == nullptr) return;
        library_.setState(pipeline_, kStopped);
        if (source_ != nullptr) library_.release(source_);
        if (sink_ != nullptr) library_.release(sink_);
        library_.release(pipeline_);
    }

    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    /** Tell if the chain can start. */
    bool working() const noexcept { return working_; }

    /**
     * Change a setting of an element.
     * @param element  The name of the element in the chain.
     * @param name     The setting.
     * @param value    The value.
     */
    void set(const char* element, const char* name, unsigned value) {
        const Object object = library_.find(pipeline_, element);
        if (object == nullptr) return;
        library_.setProperties(object, name, value, nullptr);
        library_.release(object);
    }

    /** Ask for a frame that does not use other frames. */
    void askForKeyFrame() { library_.sendEvent(sink_, library_.keyFrameEvent(kNoTime, 1, 0)); }

    /**
     * Send data into the chain and wait for its result.
     * @param size  The number of bytes of the input.
     * @param fill  Writes the input. Its parameters are the library and the buffer.
     * @param read  Reads the result. Its parameters are the library and the buffer.
     * @return False if there is no result in time.
     */
    template <class Fill, class Read>
    bool process(std::size_t size, Fill fill, Read read) {
        using std::chrono::nanoseconds;
        using std::chrono::seconds;
        const Object input = library_.makeBuffer(nullptr, size, nullptr);
        if (input == nullptr) return false;
        fill(library_, input);
        if (library_.push(source_, input) != 0) return false;
        // The first frame also starts the hardware.
        const nanoseconds limit = started_ ? seconds(1) : seconds(3);
        started_ = true;
        const Object sample = library_.pull(sink_, static_cast<std::uint64_t>(limit.count()));
        if (sample == nullptr) return false;
        const bool correct = read(library_, library_.sampleBuffer(sample));
        library_.releaseSample(sample);
        return correct;
    }

private:
    const Library& library_ = Library::get();
    Object pipeline_ = nullptr;
    Object source_ = nullptr;
    Object sink_ = nullptr;
    bool working_ = false;
    bool started_ = false;
};

/** Encodes with a GStreamer chain. */
class Encoder final : public VideoEncoder {
public:
    /**
     * Make the encoder. Call working() before you use it.
     * @param format    The properties of the video.
     * @param elements  The elements of the encoder. The encoder has the name "encoder".
     * @param unit      The bits in one unit of the bit rate.
     */
    Encoder(const VideoFormat& format, const std::string& elements, int unit)
        : size_(format.size),
          unit_(unit),
          pipeline_("video/x-raw,format=BGRx,width=" + std::to_string(size_.width) + ",height=" +
                        std::to_string(size_.height) + ",framerate=" + std::to_string(format.framesPerSecond) + "/1",
                    steadyTime(format) + " ! videoconvert ! " + elements +
                        " ! h264parse config-interval=-1 ! video/x-h264,stream-format=byte-stream,alignment=au") {}

    /** Tell if the chain can start. */
    bool working() const noexcept { return pipeline_.working(); }

    bool encode(const Pixel* pixels, std::ptrdiff_t stride, bool keyFrame, std::vector<std::uint8_t>& out) override {
        if (keyFrame && !first_) pipeline_.askForKeyFrame();
        first_ = false;
        const std::size_t row = static_cast<std::size_t>(size_.width) * sizeof(Pixel);
        return pipeline_.process(
            static_cast<std::size_t>(size_.height) * row,
            [&](const Library& library, Object buffer) {
                for (int y = 0; y < size_.height; ++y) {
                    library.fillBuffer(buffer, static_cast<std::size_t>(y) * row, pixels + y * stride, row);
                }
            },
            [&](const Library& library, Object buffer) {
                const std::size_t start = out.size();
                const std::size_t length = library.bufferSize(buffer);
                out.resize(start + length);
                return library.readBuffer(buffer, 0, out.data() + start, length) == length;
            });
    }

    void setBitRate(int bitRate) override {
        pipeline_.set("encoder", "bitrate", static_cast<unsigned>(bitRate / unit_));
    }

private:
    /**
     * Get an element that gives each picture the usual time after the one before it. With
     * the real time, the frames become larger when the network is slow.
     * @param format  The properties of the video.
     */
    static std::string steadyTime(const VideoFormat& format) {
        const std::uint64_t bytes = format.size.area() * sizeof(Pixel) * static_cast<std::uint64_t>(format.framesPerSecond);
        return "identity datarate=" + std::to_string(std::min<std::uint64_t>(bytes, std::numeric_limits<int>::max()));
    }

    Size size_;
    int unit_;
    Pipeline pipeline_;
    bool first_ = true;
};

/** Decodes with a GStreamer chain. */
class Decoder final : public VideoDecoder {
public:
    /**
     * Make the decoder. Call working() before you use it.
     * @param size      The size of the video.
     * @param elements  The elements of the decoder.
     */
    Decoder(Size size, const std::string& elements)
        : size_(size),
          pipeline_("video/x-h264,stream-format=byte-stream,alignment=au",
                    "h264parse ! " + elements + " ! videoconvert ! video/x-raw,format=BGRx") {}

    /** Tell if the chain can start. */
    bool working() const noexcept { return pipeline_.working(); }

    bool decode(std::span<const std::uint8_t> frame, const VideoTarget& target) override {
        return pipeline_.process(
            frame.size(),
            [&](const Library& library, Object buffer) { library.fillBuffer(buffer, 0, frame.data(), frame.size()); },
            [&](const Library& library, Object buffer) {
                const std::size_t row = static_cast<std::size_t>(size_.width) * sizeof(Pixel);
                if (library.bufferSize(buffer) != static_cast<std::size_t>(size_.height) * row) return false;
                const std::size_t part = static_cast<std::size_t>(target.size.width) * sizeof(Pixel);
                for (int y = 0; y < target.size.height; ++y) {
                    Pixel* const to = target.pixels + y * target.stride;
                    library.readBuffer(buffer, static_cast<std::size_t>(y) * row, to, part);
                    for (int x = 0; x < target.size.width; ++x) to[x] &= 0x00FFFFFF;
                }
                return true;
            });
    }

private:
    Size size_;
    Pipeline pipeline_;
};

/** One element that can encode or decode. */
struct Candidate {
    const char* name;
    const char* settings;   ///< The settings without the bit rate.
    int bitRateUnit = 1000; ///< The bits in one unit of the bit rate.
};

// The hardware comes first. The list has no x264, because its license does
// not permit the commercial version of SolidVNC.
constexpr std::array kEncoders = {
    Candidate{"vah264lpenc", "rate-control=cbr b-frames=0 ref-frames=1 key-int-max=1024"},
    Candidate{"vah264enc", "rate-control=cbr b-frames=0 ref-frames=1 key-int-max=1024"},
    Candidate{"nvh264enc", "rc-mode=cbr zerolatency=true gop-size=-1"},
    Candidate{"qsvh264enc", "rate-control=cbr b-frames=0 low-latency=true gop-size=1024"},
    Candidate{"openh264enc", "rate-control=bitrate complexity=low gop-size=1024 multi-thread=0", 1},
};
constexpr std::array kDecoders = {
    Candidate{"vah264dec", ""},
    Candidate{"nvh264dec", ""},
    Candidate{"avdec_h264", "max-threads=1"},
    Candidate{"openh264dec", ""},
};

/**
 * Write the name and the settings of an element.
 * @param candidate  The element.
 */
std::string describe(const Candidate& candidate) { return std::string(candidate.name) + ' ' + candidate.settings; }

/** Selects the elements that operate on this computer. */
class GstreamerCodec final : public VideoCodec {
public:
    std::unique_ptr<VideoEncoder> makeEncoder(const VideoFormat& format) const override {
        const std::vector<Pixel> black(static_cast<std::size_t>(format.size.area()));
        for (const Candidate& candidate : kEncoders) {
            if (!exists(candidate)) continue;
            auto encoder = std::make_unique<Encoder>(
                format, describe(candidate) + " name=encoder bitrate=" + std::to_string(format.bitRate / candidate.bitRateUnit),
                candidate.bitRateUnit);
            // An element can be there without its hardware, thus try it.
            std::vector<std::uint8_t> out;
            if (!encoder->working() || !encoder->encode(black.data(), format.size.width, true, out)) continue;
            return encoder;
        }
        return nullptr;
    }

    std::unique_ptr<VideoDecoder> makeDecoder(Size size) const override {
        for (const Candidate& candidate : kDecoders) {
            if (!exists(candidate)) continue;
            auto decoder = std::make_unique<Decoder>(size, describe(candidate));
            if (decoder->working()) return decoder;
        }
        return nullptr;
    }

    bool canDecode() const override {
        return std::any_of(kDecoders.begin(), kDecoders.end(), exists);
    }

private:
    /**
     * Tell if the computer has an element.
     * @param candidate  The element.
     */
    static bool exists(const Candidate& candidate) {
        const Library& library = Library::get();
        const Object plugin = library.findPlugin(candidate.name);
        if (plugin != nullptr) library.release(plugin);
        return plugin != nullptr;
    }
};

}  // namespace

const VideoCodec* systemCodec() {
    static const GstreamerCodec codec;
    return Library::get().complete ? &codec : nullptr;
}

}  // namespace solidvnc::video
