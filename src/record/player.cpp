// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/record/player.h"

#include <algorithm>
#include <chrono>
#include <utility>

#include "decoder.h"
#include "format.h"
#include "messages.h"
#include "monitors.h"
#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/unicode.h"
#include "solidvnc/rfb/encodings.h"
#include "sound_messages.h"

namespace solidvnc::record {
namespace {

constexpr std::size_t kMaxDamage = 4096;

/** Gives the data of one block. */
class BlockStream final : public InputStream {
public:
    /**
     * Use the data of a block.
     * @param data  The data. It must exist longer than the stream.
     */
    explicit BlockStream(std::span<const std::uint8_t> data) : data_(data) {}

    std::size_t readSome(std::span<std::uint8_t> out) override {
        const std::size_t count = std::min(out.size(), data_.size());
        std::copy_n(data_.begin(), count, out.begin());
        data_ = data_.subspan(count);
        return count;
    }

private:
    std::span<const std::uint8_t> data_;
};

/** Stop because the file is not correct. */
[[noreturn]] void failDamaged() { throw ProtocolError("The recording is damaged."); }

/**
 * Get a 64-bit value.
 * @param reader  The source.
 */
std::uint64_t readU64(ByteReader& reader) {
    const std::uint64_t high = reader.u32();
    return high << 32 | reader.u32();
}

/**
 * Make text that is always correct UTF-8.
 * @param data  The bytes in the file.
 */
std::string readText(std::span<const std::uint8_t> data) {
    return wideToUtf8(utf8ToWide(std::string(data.begin(), data.end())));
}

/** Make the decoder for the pictures in a segment. */
std::unique_ptr<rfb::Decoder> makeDecoder() {
    for (auto& decoder : rfb::makeDecoders()) {
        if (decoder->encoding() == rfb::encoding::kZstd) return std::move(decoder);
    }
    return nullptr;
}

}  // namespace

Player::Player(std::unique_ptr<Source> file, SessionListener& listener, PlayerOptions options)
    : Session(listener), file_(std::move(file)), options_(options) {}

Player::~Player() = default;

// --- Functions of the viewer ---

void Player::pause(bool on) {
    {
        const std::scoped_lock lock(mutex_);
        const std::uint32_t time = now();
        paused_ = on;
        setNow(time);
    }
    wake_.notify_all();
}

void Player::setSpeed(double speed) {
    {
        const std::scoped_lock lock(mutex_);
        const std::uint32_t time = now();
        speed_ = std::clamp(speed, 0.1, 100.0);
        setNow(time);
    }
    wake_.notify_all();
}

void Player::seek(std::uint32_t time) {
    {
        const std::scoped_lock lock(mutex_);
        target_ = time;
    }
    wake_.notify_all();
}

std::uint32_t Player::position() const {
    const std::scoped_lock lock(mutex_);
    return target_ ? std::min(*target_, duration_) : now();
}

std::uint32_t Player::duration() const {
    const std::scoped_lock lock(mutex_);
    return duration_;
}

std::int64_t Player::startTime() const {
    const std::scoped_lock lock(mutex_);
    return startTime_;
}

bool Player::complete() const {
    const std::scoped_lock lock(mutex_);
    return complete_;
}

std::uint32_t Player::now() const {
    double time = clockTime_;
    if (!paused_) time += static_cast<double>(clockMs() - clockStart_) * speed_;
    return static_cast<std::uint32_t>(std::min<double>(time, duration_));
}

void Player::setNow(std::uint32_t time) {
    clockTime_ = time;
    clockStart_ = clockMs();
}

void Player::interrupt() noexcept {
    {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
    }
    wake_.notify_all();
}

// --- The structure of the file ---

void Player::open() {
    std::uint8_t header[kHeaderSize];
    if (file_->size() < kHeaderSize) throw ProtocolError("The file is not a SolidVNC recording.");
    file_->read(0, header);
    if (!std::equal(kMagic.begin(), kMagic.end(), header)) {
        throw ProtocolError("The file is not a SolidVNC recording.");
    }
    const std::span<const std::uint8_t> values = std::span(header).subspan(kMagic.size());
    if (rfb::readNumber(values.first(4)) != kVersion) {
        throw UnsupportedError("A newer version of SolidVNC made this recording.");
    }
    const bool complete = readIndex();
    if (!complete) findSegments();
    if (segments_.empty()) throw ProtocolError("The recording has no picture.");
    position_ = segments_.front().position;

    const std::scoped_lock lock(mutex_);
    startTime_ = static_cast<std::int64_t>(rfb::readNumber(values.subspan(4, 8)));
    complete_ = complete;
    setNow(0);
}

std::optional<Player::Block> Player::readBlock(std::uint64_t position) {
    const std::uint64_t size = file_->size();
    if (position > size || size - position < kBlockHeaderSize) return std::nullopt;
    std::uint8_t header[kBlockHeaderSize];
    file_->read(position, header);
    const std::span<const std::uint8_t> values = header;
    Block block;
    block.type = header[0];
    block.time = static_cast<std::uint32_t>(rfb::readNumber(values.subspan(1, 4)));
    block.size = static_cast<std::uint32_t>(rfb::readNumber(values.subspan(5, 4)));
    block.data = position + kBlockHeaderSize;
    if (block.size > kMaxBlock || block.size > size - block.data) return std::nullopt;
    return block;
}

bool Player::readIndex() {
    const std::uint64_t size = file_->size();
    if (size < kHeaderSize + kTrailerSize) return false;
    std::uint8_t trailer[kTrailerSize];
    file_->read(size - kTrailerSize, trailer);
    if (!std::equal(kEndMagic.begin(), kEndMagic.end(), trailer + 8)) return false;
    const std::uint64_t position = rfb::readNumber(std::span(trailer).first(8));
    const std::optional<Block> block = readBlock(position);
    if (!block || block->type != static_cast<std::uint8_t>(BlockType::End) ||
        block->end() != size) {
        return false;
    }
    std::vector<std::uint8_t> data(block->size);
    file_->read(block->data, data);
    BlockStream stream(data);
    ByteReader reader(stream);
    const std::uint32_t count = reader.u32();
    if (block->size != 4 + std::uint64_t{count} * 12 + kTrailerSize) return false;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t time = reader.u32();
        segments_.push_back({time, readU64(reader)});
    }
    const bool sorted = std::ranges::is_sorted(segments_, {}, &Segment::time);
    if (!sorted || count == 0) {
        segments_.clear();
        return false;
    }
    end_ = position;
    const std::scoped_lock lock(mutex_);
    duration_ = block->time;
    return true;
}

void Player::findSegments() {
    std::uint32_t time = 0;
    end_ = kHeaderSize;
    while (const std::optional<Block> block = readBlock(end_)) {
        if (stopping()) return;
        time = std::max(time, block->time);
        if (block->type == static_cast<std::uint8_t>(BlockType::Start)) {
            segments_.push_back({time, end_});
        }
        end_ = block->end();
    }
    const std::scoped_lock lock(mutex_);
    duration_ = time;
}

// --- The time ---

void Player::step() {
    std::unique_lock lock(mutex_);
    if (stopped_) return;
    if (const auto target = std::exchange(target_, std::nullopt)) {
        setNow(std::min(*target, duration_));
        lock.unlock();
        return jump(*target);
    }
    lock.unlock();
    const std::optional<Block> block = position_ < end_ ? readBlock(position_) : std::nullopt;
    if (!block && position_ < end_) failDamaged();
    lock.lock();
    if (stopped_ || target_) return;
    // A change of the time, the speed or the pause comes back to this function.
    if (!block || (paused_ && block->time > now())) return wake_.wait(lock);
    if (const std::uint32_t time = now(); block->time > time) {
        const double wait = std::min((block->time - time) / speed_, 1000.0);
        wake_.wait_for(lock, std::chrono::milliseconds(static_cast<int>(wait) + 1));
        return;
    }
    const bool usualSpeed = speed_ == 1;
    lock.unlock();
    playSound_ = usualSpeed;
    use(*block);
}

void Player::jump(std::uint32_t time) {
    // The first segment is the only one that can start after the time.
    auto segment = std::ranges::upper_bound(segments_, time, {}, &Segment::time);
    if (segment != segments_.begin()) --segment;
    time = std::max(time, segment->time);
    // Blocks that were used are necessary again only if the time goes back.
    if (used_ > time || segment->position >= position_) position_ = segment->position;
    used_ = 0;
    quiet_ = true;
    while (position_ < end_ && !stopping()) {
        const std::optional<Block> block = readBlock(position_);
        if (!block) failDamaged();
        if (block->time > time) break;
        use(*block);
        const std::scoped_lock lock(mutex_);
        if (target_) break;  // The user continues to move the position.
    }
    quiet_ = false;
    showAll();
}

void Player::showAll() {
    damage_.clear();
    const Size size = picture_.size();
    if (stopping()) return;
    if (size.area() == 0) failDamaged();
    listener().onLayoutChanged(size, monitors_);
    listener().onNameChanged(name_);
    listener().onCursor(cursor_);
    listener().onUpdate(picture_, {{0, 0, size.width, size.height}});
}

// --- The blocks ---

void Player::use(const Block& block) {
    position_ = block.end();
    used_ = std::max(used_, block.time);
    data_.resize(block.size);
    file_->read(block.data, data_);
    BlockStream stream(data_);
    ByteReader reader(stream);
    try {
        switch (static_cast<BlockType>(block.type)) {
            case BlockType::Start: return useStart(reader);
            case BlockType::Picture: return usePicture(reader);
            case BlockType::LastPicture:
                usePicture(reader);
                if (!quiet_ && !damage_.empty()) listener().onUpdate(picture_, damage_);
                return damage_.clear();
            case BlockType::Cursor: return useCursor(reader);
            case BlockType::Name: {
                std::string name = readText(data_);
                if (name == name_) return;
                name_ = std::move(name);
                if (!quiet_) listener().onNameChanged(name_);
                return;
            }
            case BlockType::Sound: return useSound();
            case BlockType::Chat: return useChat();
            case BlockType::End: return;
        }
        // A newer version can have more types. Ignore them.
    } catch (const ServerClosedError&) {
        failDamaged();  // The block has too little data.
    }
}

void Player::useStart(ByteReader& reader) {
    const int width = reader.u16();
    const int height = reader.u16();
    const Size size{width, height};
    if (size.area() == 0) failDamaged();
    if (size.area() > options_.maxPixels) throw LimitError("The picture is too large.");
    std::vector<Monitor> monitors(reader.u8());
    for (Monitor& monitor : monitors) monitor = rfb::readMonitor(reader);
    decoder_ = makeDecoder();
    sound_ = std::make_unique<rfb::SoundReader>();
    damage_.clear();
    if (size == picture_.size() && monitors == monitors_) return;
    picture_.resize(size);
    monitors_ = std::move(monitors);
    if (!quiet_) listener().onLayoutChanged(size, monitors_);
}

void Player::usePicture(ByteReader& reader) {
    for (int count = reader.u16(); count > 0; --count) {
        const int x = reader.u16();
        const int y = reader.u16();
        const int width = reader.u16();
        const int height = reader.u16();
        const Rect area{x, y, width, height};
        // The first block must be a start block, and it makes the decoder.
        if (!decoder_ || reader.s32() != decoder_->encoding() || area.empty() ||
            !area.fitsIn(picture_.size())) {
            failDamaged();
        }
        decoder_->decode(reader, area, picture_);
        if (damage_.size() == kMaxDamage) {
            damage_.assign(1, {0, 0, picture_.size().width, picture_.size().height});
        }
        damage_.push_back(area);
    }
}

void Player::useCursor(ByteReader& reader) {
    CursorImage cursor;
    cursor.size.width = reader.u16();
    cursor.size.height = reader.u16();
    cursor.hotspot.x = reader.u16();
    cursor.hotspot.y = reader.u16();
    if (std::max(cursor.size.width, cursor.size.height) > rfb::kMaxCursorSide) failDamaged();
    cursor.pixels.resize(static_cast<std::size_t>(cursor.size.area()));
    for (Pixel& pixel : cursor.pixels) pixel = reader.u32();
    if (cursor == cursor_) return;
    cursor_ = std::move(cursor);
    if (!quiet_) listener().onCursor(cursor_);
}

void Player::useSound() {
    if (data_.empty() || !sound_) failDamaged();
    const bool play = !quiet_ && playSound_;
    if (play || data_[0] == rfb::kSoundFormat) {
        sound_->read(data_[0], std::span(data_).subspan(1), listener());
    }
}

void Player::useChat() {
    if (data_.empty() || data_.size() < std::size_t{data_[0]} + 2) failDamaged();
    if (quiet_) return;
    const std::span<const std::uint8_t> data = std::span(data_).subspan(1);
    const std::size_t nameSize = data_[0];
    listener().onChat(readText(data.subspan(nameSize)), readText(data.first(nameSize)));
}

}  // namespace solidvnc::record
