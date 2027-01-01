// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/record/recorder.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <exception>
#include <utility>

#include "damage_map.h"
#include "encoder.h"
#include "format.h"
#include "monitors.h"
#include "rectangles.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/rfb/encodings.h"
#include "sound_messages.h"

namespace solidvnc::record {
namespace {

/** The sound can wait for this time if the disk is slow. */
constexpr int kMaxSoundWaitMs = 10'000;

/** The pixels in one block of the file, in compressed bytes. */
constexpr std::size_t kPictureBlock = 256 * 1024;

/**
 * A new segment has the full picture. It starts after this time, if the
 * segment is also some times larger than the full picture was. Thus seek() is
 * quick, and the full pictures do not make the file much larger.
 */
constexpr std::uint32_t kSegmentTime = 30'000;
constexpr std::uint64_t kSegmentPictures = 4;

}  // namespace

/** Writes the blocks of the file. */
class Recorder::Writer {
public:
    /**
     * Write the start of the file.
     * @param file  The file.
     */
    explicit Writer(std::unique_ptr<OutputStream> file) : file_(std::move(file)) {}

    /** Write the first bytes of the file. */
    void begin() {
        ByteWriter header;
        header.text(kMagic).u32(kVersion).u64(static_cast<std::uint64_t>(std::time(nullptr)));
        write(header);
    }

    /** Get the number of bytes that are in the file. */
    std::uint64_t size() const noexcept { return size_; }

    /**
     * Tell if it is time for a new segment.
     * @param time  The current time.
     */
    bool needsSegment(std::uint32_t time) const {
        return segments_.empty() ||
               (time - segments_.back().first >= kSegmentTime &&
                size_ - segments_.back().second >= kSegmentPictures * fullPicture_);
    }

    /**
     * Start a segment. All of the picture, the pointer and the name must come after it.
     * @param time    The time.
     * @param layout  The size and the screens.
     */
    void putStart(std::uint32_t time, const rfb::ScreenLayout& layout) {
        segments_.emplace_back(time, size_);
        encoder_ = rfb::makeEncoder(rfb::encoding::kZstd);
        fullPicture_ = 0;
        ByteWriter data;
        const std::size_t count = std::min<std::size_t>(layout.monitors.size(), 0xFF);
        data.u16(rfb::clampToU16(layout.size.width)).u16(rfb::clampToU16(layout.size.height));
        data.u8(static_cast<std::uint8_t>(count));
        for (std::size_t i = 0; i < count; ++i) rfb::putMonitor(data, layout.monitors[i]);
        put(BlockType::Start, time, data);
    }

    /**
     * Write changed areas of the picture.
     * @param time    The time.
     * @param screen  The picture.
     * @param areas   The areas.
     */
    void putPicture(std::uint32_t time, const rfb::ServerScreen& screen,
                    const std::vector<Rect>& areas) {
        const std::uint64_t start = size_;
        ByteWriter data;
        std::uint16_t count = 0;
        const auto flush = [&](BlockType type) {
            ByteWriter block;
            put(type, time, block.u16(count).bytes(data.data()));
            data.clear();
            count = 0;
        };
        for (const Rect& area : rfb::cut(areas, encoder_->maxBlock())) {
            if (data.size() >= kPictureBlock || count == 0xFFFF) flush(BlockType::Picture);
            pixels_.resize(static_cast<std::size_t>(Size{area.width, area.height}.area()));
            screen.copy(area, pixels_);
            rfb::putHeader(data, area, encoder_->encoding());
            encoder_->encode({pixels_, area.width, area.height}, format_, {}, data);
            ++count;
        }
        flush(BlockType::LastPicture);
        // The first picture of a segment is the full one.
        if (fullPicture_ == 0) fullPicture_ = size_ - start;
    }

    /**
     * Write the shape of the mouse pointer.
     * @param time    The time.
     * @param cursor  The shape.
     */
    void putCursor(std::uint32_t time, const CursorImage& cursor) {
        ByteWriter data;
        data.u16(rfb::clampToU16(cursor.size.width)).u16(rfb::clampToU16(cursor.size.height));
        data.u16(rfb::clampToU16(cursor.hotspot.x)).u16(rfb::clampToU16(cursor.hotspot.y));
        for (const Pixel pixel : cursor.pixels) data.u32(pixel);
        put(BlockType::Cursor, time, data);
    }

    /** Write the end of the file, with the list of the segments. */
    void putEnd(std::uint32_t time) {
        ByteWriter data;
        const std::uint64_t position = size_;
        // The list has a limit, thus the block also has one. The player then
        // starts at an earlier segment.
        const std::size_t step = segments_.size() / kMaxListed + 1;
        data.u32(static_cast<std::uint32_t>((segments_.size() + step - 1) / step));
        for (std::size_t i = 0; i < segments_.size(); i += step) {
            data.u32(segments_[i].first).u64(segments_[i].second);
        }
        put(BlockType::End, time, data.u64(position).text(kEndMagic));
    }

    /**
     * Write a block.
     * @param type  The type.
     * @param time  The time.
     * @param data  The data.
     */
    void put(BlockType type, std::uint32_t time, const ByteWriter& data) {
        ByteWriter block;
        block.u8(static_cast<std::uint8_t>(type)).u32(time);
        write(block.u32(static_cast<std::uint32_t>(data.size())).bytes(data.data()));
    }

private:
    static constexpr std::size_t kMaxListed = 100'000;

    /**
     * Add bytes to the file.
     * @param data  The bytes.
     */
    void write(const ByteWriter& data) {
        file_->write(data.data());
        size_ += data.size();
    }

    std::unique_ptr<OutputStream> file_;
    std::uint64_t size_ = 0;
    std::vector<std::pair<std::uint32_t, std::uint64_t>> segments_;  ///< Times and positions.
    std::uint64_t fullPicture_ = 0;
    std::unique_ptr<rfb::Encoder> encoder_;
    const rfb::PixelFormat format_;
    std::vector<Pixel> pixels_;
};

Recorder::Recorder(rfb::ServerScreen& screen, std::unique_ptr<OutputStream> file,
                   std::function<void(const std::string&)> onFailed, RecorderOptions options)
    : screen_(screen),
      onFailed_(std::move(onFailed)),
      interval_(static_cast<std::uint32_t>(1000 / std::clamp(options.picturesPerSecond, 1, 1000))),
      damage_(std::make_unique<rfb::DamageMap>()),
      sound_(std::make_unique<rfb::SoundSender>(options.soundBitRate, kMaxSoundWaitMs)),
      start_(clockMs()),
      writer_(std::make_unique<Writer>(std::move(file))) {
    screen_.subscribe(*this);
    thread_ = std::thread([this] { write(); });
}

Recorder::~Recorder() {
    stop();
    screen_.unsubscribe(*this);
}

void Recorder::addSound(const SoundFormat& format, std::span<const std::int16_t> samples) {
    {
        const std::scoped_lock lock(mutex_);
        if (paused_ || ending_ || !sound_->put(format, samples, now())) return;
    }
    wake_.notify_all();
}

void Recorder::addChat(std::string_view text, std::string_view sender) {
    {
        const std::scoped_lock lock(mutex_);
        if (paused_ || ending_) return;
        chat_.push_back({now(), std::string(text.substr(0, kMaxChat)),
                         std::string(sender.substr(0, 0xFF))});
    }
    wake_.notify_all();
}

void Recorder::pause(bool on) {
    {
        const std::scoped_lock lock(mutex_);
        if (ending_ || std::exchange(paused_, on) == on) return;
        if (on) {
            pauseStart_ = clockMs();
        } else {
            start_ += clockMs() - pauseStart_;
        }
    }
    wake_.notify_all();
}

void Recorder::stop() {
    {
        const std::scoped_lock lock(mutex_);
        if (!ending_ && !paused_) pauseStart_ = clockMs();
        ending_ = true;
    }
    wake_.notify_all();
    const std::scoped_lock lock(stopMutex_);
    if (thread_.joinable()) thread_.join();
}

std::uint32_t Recorder::duration() const {
    const std::scoped_lock lock(mutex_);
    return now();
}

std::uint64_t Recorder::size() const {
    const std::scoped_lock lock(mutex_);
    return size_;
}

std::uint32_t Recorder::now() const {
    const std::uint64_t clock = paused_ || ending_ ? pauseStart_ : clockMs();
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(clock - start_, 0xFFFFFFFF));
}

void Recorder::onScreenChanged(rfb::ServerScreen::Change change, std::span<const Rect> damage) {
    using Change = rfb::ServerScreen::Change;
    {
        const std::scoped_lock lock(mutex_);
        switch (change) {
            case Change::Picture:
                for (const Rect& area : damage) damage_->add(area);
                break;
            case Change::Layout: layoutChanged_ = true; break;
            case Change::Cursor: cursorChanged_ = true; break;
            case Change::Name: nameChanged_ = true; break;
        }
    }
    wake_.notify_all();
}

bool Recorder::hasPicture() const {
    return !paused_ && (layoutChanged_ || cursorChanged_ || nameChanged_ || !damage_->empty());
}

void Recorder::write() {
    try {
        writer_->begin();
        std::uint64_t nextPicture = 0;  // The clock time.
        for (bool last = false; !last;) {
            std::unique_lock lock(mutex_);
            const auto ready = [&] {
                return ending_ || !chat_.empty() || !sound_->empty() ||
                       (hasPicture() && clockMs() >= nextPicture);
            };
            while (!ready()) {
                const std::uint64_t clock = clockMs();
                if (hasPicture() && clock < nextPicture) {
                    wake_.wait_for(lock, std::chrono::milliseconds(nextPicture - clock));
                } else {
                    wake_.wait(lock);
                }
            }
            last = ending_;
            // Without a pause, a short recording also has a picture.
            if (hasPicture() && (last || clockMs() >= nextPicture)) {
                nextPicture = clockMs() + interval_;
                writePicture(lock);
            }
            writeEvents(lock);
            size_ = writer_->size();
        }
        writer_->putEnd(duration());
        const std::scoped_lock lock(mutex_);
        size_ = writer_->size();
    } catch (const std::exception& error) {
        {
            const std::scoped_lock lock(mutex_);
            if (!ending_ && !paused_) pauseStart_ = clockMs();
            ending_ = true;
            chat_.clear();
            sound_->restart();
        }
        if (onFailed_) onFailed_(error.what());
    }
    writer_.reset();  // This closes the file.
}

void Recorder::writePicture(std::unique_lock<std::mutex>& lock) {
    const std::uint32_t time = now();
    const bool segment = std::exchange(layoutChanged_, false) || writer_->needsSegment(time);
    const rfb::ScreenLayout layout = screen_.layout();
    if (segment) {
        damage_->resize(layout.size);
        sound_->repeatFormat();
    }
    const bool cursorChanged = std::exchange(cursorChanged_, false) || segment;
    const bool nameChanged = std::exchange(nameChanged_, false) || segment;
    const std::vector<Rect> areas = damage_->take();
    lock.unlock();

    if (segment) writer_->putStart(time, layout);
    if (nameChanged) writer_->put(BlockType::Name, time, ByteWriter().text(screen_.name()));
    if (const auto cursor = screen_.cursor(); cursorChanged && cursor) {
        writer_->putCursor(time, *cursor);
    }
    if (!areas.empty()) writer_->putPicture(time, screen_, areas);
    lock.lock();
}

void Recorder::writeEvents(std::unique_lock<std::mutex>& lock) {
    while (!sound_->empty() || !chat_.empty()) {
        ByteWriter data;
        BlockType type = BlockType::Chat;
        std::uint32_t time = 0;
        if (chat_.empty() || (!sound_->empty() && sound_->time() <= chat_.front().time)) {
            type = BlockType::Sound;
            time = sound_->time();
            sound_->take(data);
        } else {
            const Chat& chat = chat_.front();
            time = chat.time;
            data.u8(static_cast<std::uint8_t>(chat.sender.size())).text(chat.sender).text(chat.text);
            chat_.pop_front();
        }
        lock.unlock();
        writer_->put(type, time, data);
        lock.lock();
    }
}

}  // namespace solidvnc::record
