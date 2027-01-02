// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/rfb/server_session.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "connection.h"
#include "damage_map.h"
#include "encoder.h"
#include "messages.h"
#include "monitors.h"
#include "peer_channel.h"
#include "pixel_format.h"
#include "rectangles.h"
#include "server_sign_in.h"
#include "solid_sign_in.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"
#include "solidvnc/rfb/encodings.h"
#include "video_rate.h"
#include "video_sender.h"

namespace solidvnc::rfb {
namespace {

constexpr std::size_t kMaxRectangles = 0xFFFE;
constexpr std::size_t kExtra = 3;  ///< The pointer, the name and the video.
constexpr std::size_t kSendSize = 64 * 1024;
constexpr std::chrono::milliseconds kVideoTime{100};  ///< The time between two looks for the end of a video.

/** The cells of old video in one update. Thus other changes do not wait for a full photo. */
constexpr int kBlurredCells = 32;

}  // namespace

/** All that the session sends at one time. */
struct ServerSession::Update {
    std::shared_ptr<const PixelFormat> format;
    bool colorMap = false;
    bool bell = false;
    std::optional<std::string> clipboard;

    bool picture = false;  ///< There is an update message. The values below are its contents.
    bool newLayout = false;
    bool answer = false;  ///< The new layout is the answer to a request of this client.
    bool refused = false;
    bool knowsScreens = false;
    ScreenLayout layout;
    std::shared_ptr<const CursorImage> cursor;
    std::optional<std::string> name;
    std::int32_t encoding = 0;
    Compression compression;
    std::vector<Rect> areas;
    std::optional<Rect> video;  ///< The video area, if it changed.
};

ServerSession::ServerSession(std::unique_ptr<Stream> stream, ServerScreen& screen,
                             const tls::Credentials& credentials, ServerListener& listener,
                             ServerOptions options)
    : screen_(&screen),
      credentials_(credentials),
      listener_(listener),
      options_(options),
      connection_(std::make_unique<Connection>(std::move(stream))),
      peer_(std::make_unique<PeerChannel>(PeerSide::Server, options.features, listener,
                                          [this] { wakeSender(); }, options.soundBitRate)),
      format_(std::make_shared<const PixelFormat>()),
      compression_(std::make_unique<Compression>()),
      damage_(std::make_unique<DamageMap>()),
      blurred_(std::make_unique<DamageMap>()),
      videoRate_(std::make_unique<VideoRate>()) {
    if (options.video != nullptr) video_ = std::make_unique<VideoSender>(*options.video);
    if (!options.acceptUserName && !options.acceptVncPassword && !options.acceptNoPassword &&
        options.tokens.empty()) {
        throw std::invalid_argument("The options permit no sign-in method.");
    }
    if (!std::ranges::all_of(options.tokens, isCorrect) || options.tokens.size() > kMaxTokenMethods) {
        throw std::invalid_argument("A single sign-on method is not correct.");
    }
}

ServerSession::~ServerSession() = default;

void ServerSession::setScreen(ServerScreen& screen) {
    if (subscribed_) throw std::logic_error("The client already has a picture.");
    screen_ = &screen;
}

void ServerSession::interrupt() noexcept { connection_->shutdown(); }

void ServerSession::finish() noexcept {
    timer_.reset();
    if (subscribed_) screen_->unsubscribe(*this);
    if (sender_.joinable()) {
        {
            const std::scoped_lock lock(mutex_);
            ending_ = true;
        }
        wake_.notify_all();
        sender_.join();
    }
    peer_->close();
}

void ServerSession::stateChanged(SessionState state) {
    listener_.onStateChanged(state);
    if (state == SessionState::Connected) listener_.onConnected(shared_);
}

template <class Action>
void ServerSession::guard(Action action) {
    try {
        action();
    } catch (const Error& error) {
        if (timer_ && timer_->expired()) {
            throw TimeoutError("The viewer was too slow in the handshake.");
        }
        {
            const std::scoped_lock lock(mutex_);
            if (failure_) std::rethrow_exception(failure_);
        }
        if (error.reason() == EndReason::ServerClosed) {
            throw ServerClosedError("The viewer closed the connection.");
        }
        throw;
    }
}

// --- Handshake ---

void ServerSession::open() {
    timer_ = std::make_unique<HandshakeTimer>(options_.handshakeTimeout,
                                              [this] { connection_->shutdown(); });
    guard([this] {
        setState(SessionState::Authenticating);
        ServerSignIn(*connection_, credentials_, listener_, options_, *timer_).run();
        initialize();
    });
    timer_.reset();
}

void ServerSession::initialize() {
    {
        // Without a password, the person at the client examines the server now.
        const TimeLimit limit(*timer_, options_.answerTimeout);
        shared_ = connection_->reader().u8() != 0;
    }
    // Subscribe first, so that no change is lost after the layout.
    screen_->subscribe(*this);
    subscribed_ = true;
    ByteWriter message;
    {
        const std::string name = screen_->name().substr(0, kMaxText);
        const std::scoped_lock lock(mutex_);
        clientSize_ = screen_->layout().size;
        damage_->resize(clientSize_);
        blurred_->clear(clientSize_);
        nameChanged_ = false;
        message.u16(clampToU16(clientSize_.width)).u16(clampToU16(clientSize_.height));
        format_->write(message);
        message.u32(static_cast<std::uint32_t>(name.size())).text(name);
    }
    connection_->send(message);
    sender_ = std::thread([this] { sendChanges(); });
}

// --- Messages from the client ---

void ServerSession::step() {
    guard([this] {
        const std::uint8_t type = connection_->reader().u8();
        if (type == kPeerMessage && peerOffered_) {
            peer_->read(connection_->reader());
            return wakeSender();
        }
        switch (type) {
            case kSetPixelFormat: return readPixelFormat();
            case kSetEncodings: return readEncodings();
            case kUpdateRequest: return readUpdateRequest();
            case kKeyEvent: return readKey();
            case kPointerEvent: return readPointer();
            case kClientCutText: return readClipboard();
            case kSetDesktopSize: return readResizeRequest();
            default: throw ProtocolError("The client sent an unknown message.");
        }
    });
}

void ServerSession::readPixelFormat() {
    connection_->reader().skip(3);
    auto format = std::make_shared<const PixelFormat>(PixelFormat::read(connection_->reader()));
    const std::scoped_lock lock(mutex_);
    colorMapChanged_ = format->needsColorMap();
    cursorChanged_ = true;  // The shape also uses the pixel format.
    format_ = std::move(format);
}

void ServerSession::readEncodings() {
    ByteReader& reader = connection_->reader();
    reader.skip(1);
    std::vector<std::int32_t> encodings;
    Compression compression;
    compression.windowLog = 0;
    bool cursor = false, name = false, size = false, screens = false, video = false;
    bool solid = false;  // The client is a SolidVNC viewer.
    for (int count = reader.u16(); count > 0; --count) {
        const std::int32_t number = reader.s32();
        solid = solid || encoding::isOurs(number);
        switch (number) {
            case encoding::kZstd:
            case encoding::kZrle:
            case encoding::kTight:
            case encoding::kHextile:
            case encoding::kRaw:
                encodings.push_back(number);
                break;
            case encoding::kH264: video = true; break;
            case encoding::kCursor: cursor = true; break;
            case encoding::kDesktopName: name = true; break;
            case encoding::kDesktopSize: size = true; break;
            case encoding::kExtendedDesktopSize: screens = true; break;
            case encoding::kPeerChannel: peerOffered_ = connection_->encrypted(); break;
            default:
                if (number >= encoding::kFirstCompressLevel &&
                    number < encoding::kFirstCompressLevel + 10) {
                    compression.level = number - encoding::kFirstCompressLevel;
                }
                if (number >= encoding::kFirstZstdWindow && number <= encoding::kLastZstdWindow) {
                    compression.windowLog = number - encoding::kFirstZstdWindow;
                }
        }
    }
    compression.windowLog =
        std::min(compression.windowLog, windowLogFor(options_.compressionMemory));
    // The client puts its best encoding first.
    const auto best = std::find_if(encodings.begin(), encodings.end(), [&](std::int32_t number) {
        return number != encoding::kZstd || compression.windowLog >= kMinWindowLog;
    });
    {
        const std::scoped_lock lock(mutex_);
        encoding_ = best != encodings.end() ? *best : encoding::kRaw;
        *compression_ = compression;
        cursorChanged_ = cursorChanged_ || (cursor && !knowsCursor_);
        // The first message with the screens tells the client that it can change the size.
        layoutChanged_ = layoutChanged_ || (screens && !knowsScreens_);
        knowsCursor_ = cursor;
        // TigerVNC 1.13 writes out of its memory if the video is narrower than the picture.
        knowsVideo_ = video && solid;
        knowsName_ = name;
        knowsSize_ = size;
        knowsScreens_ = screens;
        if (peerOffered_) peer_->start();
        checkLayout();
    }
    wake_.notify_all();
}

void ServerSession::readUpdateRequest() {
    ByteReader& reader = connection_->reader();
    const bool onlyChanges = reader.u8() != 0;
    const int x = reader.u16();
    const int y = reader.u16();
    const int width = reader.u16();
    const int height = reader.u16();
    {
        const std::scoped_lock lock(mutex_);
        updateRequested_ = true;
        videoRate_->answered(std::chrono::steady_clock::now());
        if (!onlyChanges) damage_->add({x, y, width, height});
    }
    wake_.notify_all();
}

void ServerSession::readKey() {
    ByteReader& reader = connection_->reader();
    const bool down = reader.u8() != 0;
    reader.skip(2);
    listener_.onKey(reader.u32(), down);
}

void ServerSession::readPointer() {
    ByteReader& reader = connection_->reader();
    const std::uint8_t buttons = reader.u8();
    const int x = reader.u16();
    const int y = reader.u16();
    // The client can have an old size of the picture.
    const Size size = screen_->layout().size;
    listener_.onPointer({std::min(x, size.width - 1), std::min(y, size.height - 1)}, buttons);
}

void ServerSession::readClipboard() {
    ByteReader& reader = connection_->reader();
    reader.skip(3);
    const std::uint32_t length = reader.u32();
    if (length > options_.maxClipboard) return reader.skip(length);
    listener_.onClipboard(latin1ToUtf8(reader.string(length, length, "the clipboard")));
}

void ServerSession::readResizeRequest() {
    ByteReader& reader = connection_->reader();
    reader.skip(1);
    ScreenLayout layout;
    layout.size.width = reader.u16();
    layout.size.height = reader.u16();
    const int count = reader.u8();
    reader.skip(1);
    bool correct = !Rect{0, 0, layout.size.width, layout.size.height}.empty() && count > 0;
    for (int i = 0; i < count; ++i) {
        layout.monitors.push_back(readMonitor(reader));
        correct = correct && !layout.monitors.back().area.empty() &&
                  layout.monitors.back().area.fitsIn(layout.size);
    }
    {
        const std::scoped_lock lock(mutex_);
        resizeRequested_ = true;
    }
    if (correct && listener_.onResizeRequest(layout)) return;
    {
        const std::scoped_lock lock(mutex_);
        resizeRequested_ = false;
        resizeRefused_ = knowsScreens_;
    }
    wake_.notify_all();
}

// --- Messages to the client ---

bool ServerSession::sendClipboard(std::string_view text) {
    if (state() != SessionState::Connected || stopping()) return false;
    {
        const std::scoped_lock lock(mutex_);
        clipboard_ = utf8ToLatin1(text);
    }
    wake_.notify_all();
    return true;
}

Feature ServerSession::features() const noexcept { return peer_->features(); }

PeerFiles& ServerSession::files() noexcept { return peer_->files(); }

RecordingNotice ServerSession::announceRecording(bool on) {
    return peer_->announceRecording(on);
}

void ServerSession::setNetworkCards(std::vector<NetworkCard> cards) { peer_->setNetworkCards(std::move(cards)); }

void ServerSession::permit(Feature features) { peer_->permit(features); }

void ServerSession::wakeSender() {
    {
        // The lock makes sure that the thread is not between its test and its wait.
        const std::scoped_lock lock(mutex_);
    }
    wake_.notify_all();
}

bool ServerSession::sendChat(std::string_view text, std::string_view sender) {
    return state() == SessionState::Connected && !stopping() && peer_->sendChat(text, sender);
}

bool ServerSession::sendSound(const SoundFormat& format, std::span<const std::int16_t> samples) {
    return peer_->sendSound(format, samples);
}

bool ServerSession::sendBell() {
    if (state() != SessionState::Connected || stopping()) return false;
    {
        const std::scoped_lock lock(mutex_);
        bell_ = true;
    }
    wake_.notify_all();
    return true;
}

void ServerSession::onScreenChanged(ServerScreen::Change change, std::span<const Rect> damage) {
    {
        const std::scoped_lock lock(mutex_);
        switch (change) {
            case ServerScreen::Change::Picture:
                for (const Rect& area : damage) damage_->add(area);
                break;
            case ServerScreen::Change::Layout:
                layoutChanged_ = true;
                checkLayout();
                break;
            case ServerScreen::Change::Cursor: cursorChanged_ = true; break;
            case ServerScreen::Change::Name: nameChanged_ = true; break;
        }
    }
    wake_.notify_all();
}

void ServerSession::checkLayout() {
    const Size size = screen_->layout().size;
    if (size != clientSize_) {
        // The old picture is not correct now, also if the client keeps its size.
        damage_->add({0, 0, clientSize_.width, clientSize_.height});
        layoutChanged_ = true;
    }
    layoutChanged_ = layoutChanged_ && (knowsScreens_ || (knowsSize_ && size != clientSize_));
}

bool ServerSession::canSend() const {
    return bell_ || clipboard_ || colorMapChanged_ || canUpdate() || peer_->hasOutput();
}

bool ServerSession::canUpdate() const {
    return updateRequested_ && (!damage_->empty() || !blurred_->empty() || layoutChanged_ || resizeRefused_ ||
                                (cursorChanged_ && knowsCursor_) || (nameChanged_ && knowsName_));
}

ServerSession::Update ServerSession::takeUpdate() {
    Update update;
    update.format = format_;
    update.colorMap = std::exchange(colorMapChanged_, false);
    update.bell = std::exchange(bell_, false);
    update.clipboard = std::exchange(clipboard_, std::nullopt);
    if (!canUpdate()) return update;

    update.picture = true;
    updateRequested_ = false;
    if (layoutChanged_ || resizeRefused_) {
        // The pixels come in the next update, when the client knows the new size.
        update.newLayout = std::exchange(layoutChanged_, false);
        update.refused = std::exchange(resizeRefused_, false);
        update.answer = update.newLayout && std::exchange(resizeRequested_, false);
        update.knowsScreens = knowsScreens_;
        update.layout = screen_->layout();
        if (update.newLayout) {
            clientSize_ = update.layout.size;
            damage_->resize(clientSize_);
            blurred_->clear(clientSize_);
            videoArea_.reset();
        }
        return update;
    }
    if (knowsCursor_ && std::exchange(cursorChanged_, false)) update.cursor = screen_->cursor();
    if (knowsName_ && std::exchange(nameChanged_, false)) update.name = screen_->name();
    update.encoding = encoding_;
    update.compression = *compression_;
    update.areas = damage_->take();
    const std::vector<Rect> blurred = blurred_->take(kBlurredCells);
    update.areas.insert(update.areas.end(), blurred.begin(), blurred.end());
    if (videoArea_ && remove(update.areas, *videoArea_)) update.video = videoArea_;
    return update;
}

void ServerSession::followVideo() {
    // After a new size, the client must know it first.
    const bool possible = video_ && knowsVideo_ && !videoFailed_ && !layoutChanged_;
    std::optional<Rect> area = possible ? screen_->videoArea() : std::nullopt;
    if (area && !area->fitsIn(clientSize_)) area.reset();
    if (area == videoArea_) return;
    if (videoArea_) blurred_->add(*videoArea_);
    videoArea_ = area;
}

void ServerSession::sendChanges() {
    try {
        std::unique_lock lock(mutex_);
        for (;;) {
            const auto ready = [this] {
                followVideo();
                return ending_ || canSend();
            };
            while (!ready()) {
                if (videoArea_) {
                    wake_.wait_for(lock, kVideoTime);
                } else {
                    wake_.wait(lock);
                }
            }
            if (ending_) return;
            Update update = takeUpdate();
            lock.unlock();
            send(update);
            ByteWriter message;
            while (peer_->takeMessage(message)) connection_->send(message);
            // Only one part of a file, so that the next update of the picture does not wait.
            if (peer_->take(message)) connection_->send(message);
            lock.lock();
        }
    } catch (const NetworkError&) {
        // The thread of run() finds the same failure and reports it.
        connection_->shutdown();
    } catch (...) {
        {
            const std::scoped_lock lock(mutex_);
            failure_ = std::current_exception();
        }
        connection_->shutdown();
    }
}

void ServerSession::send(Update& update) {
    ByteWriter out;
    if (update.colorMap) update.format->writeColorMap(out);
    if (update.bell) out.u8(kBell);
    if (update.clipboard) {
        out.u8(kServerCutText).pad(3);
        out.u32(static_cast<std::uint32_t>(update.clipboard->size())).text(*update.clipboard);
    }
    if (update.picture) {
        out.u8(kUpdate).pad(1);
        if (update.newLayout || update.refused) {
            putLayout(update, out);
        } else {
            return sendPixels(update, out);
        }
    }
    if (out.size() != 0) connection_->send(out);
}

void ServerSession::putLayout(const Update& update, ByteWriter& out) {
    constexpr int kReasonServer = 0;
    constexpr int kReasonThisClient = 1;
    constexpr int kProhibited = 1;
    const Size size = update.layout.size;
    if (!update.knowsScreens) {
        out.u16(1);
        return putHeader(out, {0, 0, size.width, size.height}, encoding::kDesktopSize);
    }
    const auto put = [&](int reason, int status) {
        putHeader(out, {reason, status, size.width, size.height}, encoding::kExtendedDesktopSize);
        out.u8(static_cast<std::uint8_t>(update.layout.monitors.size())).pad(3);
        for (const Monitor& monitor : update.layout.monitors) putMonitor(out, monitor);
    };
    out.u16(update.refused && update.newLayout ? 2 : 1);
    if (update.refused) put(kReasonThisClient, kProhibited);
    if (update.newLayout) put(update.answer ? kReasonThisClient : kReasonServer, 0);
}

void ServerSession::putCursor(const Update& update, ByteWriter& out) {
    const CursorImage& cursor = *update.cursor;
    const Size size = cursor.size;
    putHeader(out, {cursor.hotspot.x, cursor.hotspot.y, size.width, size.height},
              encoding::kCursor);
    std::vector<Pixel> colors = cursor.pixels;
    for (Pixel& pixel : colors) pixel &= 0x00FFFFFF;
    update.format->convert(colors);
    update.format->full().put(out, colors);
    // The mask has one bit for each pixel. A bit of 1 is a visible pixel.
    for (int y = 0; y < size.height; ++y) {
        const auto row = static_cast<std::size_t>(y) * static_cast<std::size_t>(size.width);
        for (int x = 0; x < size.width; x += 8) {
            unsigned mask = 0;
            for (int bit = 0; bit < 8 && x + bit < size.width; ++bit) {
                const Pixel pixel = cursor.pixels[row + static_cast<std::size_t>(x + bit)];
                if (pixel >> 24 >= 128) mask |= 0x80U >> bit;
            }
            out.u8(static_cast<std::uint8_t>(mask));
        }
    }
}

ByteWriter ServerSession::encodeVideo(Update& update) {
    ByteWriter out;
    int bitRate = 0;
    if (update.video) {
        const std::scoped_lock lock(mutex_);
        bitRate = videoRate_->bitRate({update.video->width, update.video->height});
    }
    if (!update.video) {
        // Keep the encoder only while its video plays.
        const std::scoped_lock lock(mutex_);
        if (video_ && !videoArea_) video_->stop();
    } else if (!video_->encode(*screen_, *update.video, bitRate, out)) {
        out.clear();
        update.areas.push_back(*update.video);
        const std::scoped_lock lock(mutex_);
        videoFailed_ = true;
    }
    return out;
}

void ServerSession::sendPixels(Update& update, ByteWriter& out) {
    const ByteWriter video = encodeVideo(update);
    std::unique_ptr<Encoder>& encoder = encoders_[update.encoding];
    if (!encoder) encoder = makeEncoder(update.encoding);
    std::vector<Rect> blocks = cut(update.areas, encoder->maxBlock());
    if (blocks.size() > kMaxRectangles - kExtra) {
        // The other areas come with the next update.
        const std::scoped_lock lock(mutex_);
        for (std::size_t i = kMaxRectangles - kExtra; i < blocks.size(); ++i) damage_->add(blocks[i]);
        blocks.resize(kMaxRectangles - kExtra);
    }
    const std::size_t extra = (update.cursor ? 1U : 0U) + (update.name ? 1U : 0U) +
                              (video.size() != 0 ? 1U : 0U);
    out.u16(static_cast<std::uint16_t>(blocks.size() + extra));
    if (update.cursor) putCursor(update, out);
    if (update.name) {
        const std::string name = update.name->substr(0, kMaxText);
        putHeader(out, {}, encoding::kDesktopName);
        out.u32(static_cast<std::uint32_t>(name.size())).text(name);
    }
    bool inParts = false;
    for (const Rect& block : blocks) {
        // Copy the pixels first. Then the work of the encoder does not stop the capture.
        pixels_.resize(static_cast<std::size_t>(Size{block.width, block.height}.area()));
        screen_->copy(block, pixels_);
        update.format->convert(pixels_);
        putHeader(out, block, update.encoding);
        encoder->encode({pixels_, block.width, block.height}, *update.format,
                        update.compression, out);
        if (out.size() >= kSendSize) {
            connection_->send(out);
            out.clear();
            inParts = true;
        }
    }
    if (video.size() != 0) {
        out.bytes(video.data());
        const std::scoped_lock lock(mutex_);
        if (!inParts) videoRate_->sent(out.size(), std::chrono::steady_clock::now());
    }
    connection_->send(out);
}

}  // namespace solidvnc::rfb
