// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/rfb/client_session.h"

#include <algorithm>
#include <stdexcept>

#include "connection.h"
#include "decoder.h"
#include "messages.h"
#include "monitors.h"
#include "peer_channel.h"
#include "pixels.h"
#include "security.h"
#include "solidvnc/base/text.h"
#include "solidvnc/rfb/encodings.h"

namespace solidvnc::rfb {
namespace {

constexpr std::uint16_t kUnknownCount = 0xFFFF;
constexpr std::size_t kMaxDamage = 4096;

/**
 * Select the decoders for a session.
 * @param options  The settings. An empty list of encodings selects all of them.
 */
std::vector<std::unique_ptr<Decoder>> selectDecoders(const ClientOptions& options) {
    const std::vector<std::int32_t>& wanted = options.encodings;
    std::vector<std::unique_ptr<Decoder>> all =
        makeDecoders(windowLogFor(options.compressionMemory));
    if (options.video != nullptr && options.video->canDecode()) all.push_back(makeVideoDecoder(*options.video));
    if (wanted.empty()) return all;
    std::vector<std::unique_ptr<Decoder>> selected;
    for (const std::int32_t number : wanted) {
        const auto found = std::find_if(all.begin(), all.end(), [&](const auto& decoder) {
            return decoder && decoder->encoding() == number;
        });
        if (found == all.end()) throw std::invalid_argument("The options have an unknown encoding.");
        selected.push_back(std::move(*found));
    }
    // A server can always send Raw data, also when the client does not offer it.
    for (auto& decoder : all) {
        if (decoder && (decoder->encoding() == encoding::kRaw || decoder->encoding() == encoding::kH264)) {
            selected.push_back(std::move(decoder));
        }
    }
    return selected;
}

}  // namespace

ClientSession::ClientSession(std::unique_ptr<Stream> stream, SessionListener& listener,
                             ClientOptions options)
    : Session(listener),
      connection_(std::make_unique<Connection>(std::move(stream))),
      reader_(connection_->reader()),
      options_(std::move(options)),
      security_(makeSecurityMethods()),
      decoders_(selectDecoders(options_)),
      peer_(std::make_unique<PeerChannel>(PeerSide::Client, options_.features, listener,
                                          [this] { sendPeerMessages(); })) {}

ClientSession::~ClientSession() = default;

Feature ClientSession::features() const noexcept {
    return Feature::Clipboard | (canResize_ ? Feature::DesktopResize : Feature::None) |
           peer_->features();
}

void ClientSession::send(const ByteWriter& message) {
    connection_->send(message);
}

void ClientSession::interrupt() noexcept { connection_->shutdown(); }

void ClientSession::finish() noexcept { peer_->close(); }

// --- Handshake ---

void ClientSession::open() {
    negotiateVersion();
    setState(SessionState::Authenticating);
    authenticate();
    initialize();
}

void ClientSession::negotiateVersion() {
    const std::uint8_t* text = reader_.take(12);
    const auto isDigit = [](std::uint8_t c) { return c >= '0' && c <= '9'; };
    const bool correct = std::equal(text, text + 4, "RFB ") && text[7] == '.' &&
                         text[11] == '\n' && std::all_of(text + 4, text + 7, isDigit) &&
                         std::all_of(text + 8, text + 11, isDigit);
    if (!correct) throw ProtocolError("The other computer is not a VNC server.");
    const int major = (text[4] - '0') * 100 + (text[5] - '0') * 10 + text[6] - '0';
    const int minor = (text[8] - '0') * 100 + (text[9] - '0') * 10 + text[10] - '0';
    if (major < 3) throw UnsupportedError("The VNC server is too old.");

    // Some servers send other numbers, for example 3.889 or 5.0. They know
    // 3.8. All of the numbers below 3.7 operate as 3.3.
    const char* answer = "RFB 003.008\n";
    if (major == 3 && minor == 7) {
        version_ = Version::V3_7;
        answer = "RFB 003.007\n";
    } else if (major == 3 && minor < 7) {
        version_ = Version::V3_3;
        answer = "RFB 003.003\n";
    }
    send(ByteWriter().text(answer));
}

std::string ClientSession::readReason() {
    return latin1ToUtf8(reader_.string(reader_.u32(), kMaxText, "the reason text"));
}

SecurityMethod& ClientSession::selectSecurity() {
    std::vector<std::uint8_t> offered;
    if (version_ == Version::V3_3) {
        // The server selects the method.
        const std::uint32_t type = reader_.u32();
        if (type == 0) throw RefusedError(readReason());
        if (type <= 0xFF) offered.push_back(static_cast<std::uint8_t>(type));
    } else {
        const std::uint8_t count = reader_.u8();
        if (count == 0) throw RefusedError(readReason());
        const std::uint8_t* types = reader_.take(count);
        offered.assign(types, types + count);
    }
    bool tooWeak = false;
    for (const auto& method : security_) {
        if (std::find(offered.begin(), offered.end(), method->type()) == offered.end()) continue;
        const std::optional<SecurityInfo> info = method->info();
        if (!info || info->encryptionBits >= options_.minimumKeyBits) return *method;
        tooWeak = true;
    }
    if (tooWeak) throw EncryptionError("The server does not have the encryption that you require.");
    throw UnsupportedError("The server has no security method that this client knows.");
}

void ClientSession::authenticate() {
    SecurityMethod& method = selectSecurity();
    SignIn session{*connection_, listener(), options_, {}, {}};
    if (const std::optional<SecurityInfo> info = method.info()) {
        session.security = *info;
        approve(session);
    }
    if (version_ != Version::V3_3) {
        send(ByteWriter().u8(static_cast<std::uint8_t>(method.type())));
    }
    method.signIn(session);
    if (version_ == Version::V3_8 || method.alwaysHasResult()) readSecurityResult();
}

void ClientSession::readSecurityResult() {
    if (reader_.u32() == 0) return;
    if (version_ == Version::V3_8) throw AuthenticationError(readReason());
    throw AuthenticationError("The server did not accept the password.");
}

void ClientSession::initialize() {
    send(ByteWriter().u8(options_.shared ? 1 : 0));
    const int width = reader_.u16();
    const int height = reader_.u16();
    reader_.skip(16);  // The pixel format of the server. The client sets a different one.
    const std::string name = reader_.string(reader_.u32(), kMaxText, "the desktop name");
    listener().onNameChanged(name);
    resize({width, height});

    // 32 bits, depth 24, little-endian, true color, 0x00RRGGBB.
    send(ByteWriter().u8(kSetPixelFormat).pad(3).u8(32).u8(24).u8(0).u8(1)
             .u16(255).u16(255).u16(255).u8(16).u8(8).u8(0).pad(3));
    peerOffered_ = connection_->encrypted();
    sendEncodings();
    requestUpdate();
}

void ClientSession::sendEncodings() {
    std::vector<std::int32_t> functions{encoding::kExtendedDesktopSize, encoding::kDesktopSize,
                                        encoding::kLastRect, encoding::kCursor,
                                        encoding::kDesktopName};
    const bool zstd = std::any_of(decoders_.begin(), decoders_.end(), [](const auto& decoder) {
        return decoder->encoding() == encoding::kZstd;
    });
    if (zstd) {
        functions.push_back(encoding::kFirstZstdWindow +
                            windowLogFor(options_.compressionMemory));
    }
    if (peerOffered_) functions.push_back(encoding::kPeerChannel);
    std::vector<std::int32_t> numbers;
    for (const auto& decoder : decoders_) {
        if (decoder->usable()) numbers.push_back(decoder->encoding());
    }
    videoOffered_ = std::ranges::find(numbers, encoding::kH264) != numbers.end();
    numbers.insert(numbers.end(), functions.begin(), functions.end());
    ByteWriter message;
    message.u8(kSetEncodings).pad(1).u16(static_cast<std::uint16_t>(numbers.size()));
    for (const std::int32_t number : numbers) message.s32(number);
    send(message);
}

// --- Messages from the server ---

void ClientSession::step() {
    const std::uint8_t type = reader_.u8();
    if (type == kPeerMessage && peerOffered_) {
        peer_->read(reader_);
        // Do not send parts of files here, because the picture would wait.
        while (sendPeerMessage(&PeerChannel::takeMessage)) {}
        return;
    }
    switch (type) {
        case kUpdate:
            return readUpdate();
        case kColorMap:
            // Only the size is important, because the client uses true color.
            reader_.skip(3);
            return reader_.skip(std::uint64_t{reader_.u16()} * 6);
        case kBell:
            return listener().onBell();
        case kServerCutText:
            return readClipboard();
        default:
            throw ProtocolError("The server sent an unknown message.");
    }
}

void ClientSession::requestUpdate() {
    const Size size = picture_.size();
    send(ByteWriter().u8(kUpdateRequest).u8(fullUpdateNeeded_ ? 0 : 1).u16(0).u16(0)
             .u16(clampToU16(size.width)).u16(clampToU16(size.height)));
    fullUpdateNeeded_ = false;
}

void ClientSession::readUpdate() {
    reader_.skip(1);
    const std::uint16_t count = reader_.u16();
    damage_.clear();
    for (std::uint32_t i = 0; count == kUnknownCount || i < count; ++i) {
        const int x = reader_.u16();
        const int y = reader_.u16();
        const int width = reader_.u16();
        const int height = reader_.u16();
        const std::int32_t number = reader_.s32();
        if (number == encoding::kLastRect) break;
        readRectangle({x, y, width, height}, number);
    }
    if (!damage_.empty()) listener().onUpdate(picture_, damage_);
    if (videoOffered_ && !std::ranges::all_of(decoders_, [](const auto& one) { return one->usable(); })) {
        // The video functions of this computer stopped. Continue without them.
        sendEncodings();
        fullUpdateNeeded_ = true;
    }
    requestUpdate();
}

void ClientSession::readRectangle(const Rect& area, std::int32_t number) {
    switch (number) {
        case encoding::kDesktopSize:
            return resize({area.width, area.height});
        case encoding::kExtendedDesktopSize:
            return readExtendedSize(area);
        case encoding::kCursor:
            return readCursor(area);
        case encoding::kDesktopName:
            return listener().onNameChanged(
                reader_.string(reader_.u32(), kMaxText, "the desktop name"));
        default:
            break;
    }
    for (const auto& decoder : decoders_) {
        if (decoder->encoding() != number) continue;
        if (!area.fitsIn(picture_.size())) {
            throw ProtocolError("The server sent a rectangle that is not in the picture.");
        }
        if (area.empty()) return;
        decoder->decode(reader_, area, picture_);
        return addDamage(area);
    }
    throw ProtocolError("The server used an encoding that the client did not offer.");
}

void ClientSession::addDamage(const Rect& area) {
    // An update can have no limit (LastRect). Do not keep an endless list.
    if (damage_.size() == kMaxDamage) {
        damage_.assign(1, {0, 0, picture_.size().width, picture_.size().height});
    }
    damage_.push_back(area);
}

void ClientSession::readCursor(const Rect& area) {
    if (area.width > kMaxCursorSide || area.height > kMaxCursorSide) {
        throw LimitError("The mouse pointer of the server is too large.");
    }
    CursorImage cursor{{area.width, area.height}, {area.x, area.y}, {}};
    if (area.empty()) {
        cursor.size = {};
        return listener().onCursor(cursor);
    }
    cursor.pixels.resize(static_cast<std::size_t>(cursor.size.area()));
    readPixels<FullPixel>(reader_, cursor.pixels);
    // The mask has one bit for each pixel. A bit of 1 is a visible pixel.
    auto pixel = cursor.pixels.begin();
    for (int y = 0; y < area.height; ++y) {
        const std::uint8_t* mask = reader_.take(static_cast<std::size_t>((area.width + 7) / 8));
        for (int x = 0; x < area.width; ++x, ++pixel) {
            const bool visible = mask[x / 8] >> (7 - x % 8) & 1;
            *pixel = visible ? *pixel | 0xFF000000 : 0;
        }
    }
    listener().onCursor(cursor);
}

void ClientSession::readExtendedSize(const Rect& area) {
    constexpr int kReasonThisClient = 1;
    const int count = reader_.u8();
    reader_.skip(3);
    std::vector<Monitor> monitors;
    for (int i = 0; i < count; ++i) {
        monitors.push_back(readMonitor(reader_));
    }
    canResize_ = true;
    // y is an error code if the server refused the request of this client.
    if (area.x == kReasonThisClient && area.y != 0) return;
    {
        const std::scoped_lock lock(layoutMutex_);
        monitors_ = std::move(monitors);
    }
    resize({area.width, area.height});
}

void ClientSession::resize(Size size) {
    if (size.area() > options_.maxPixels) throw LimitError("The remote screen is too large.");
    if (size != picture_.size()) {
        picture_.resize(size);
        // The areas before the change can be out of the new picture.
        damage_.clear();
        fullUpdateNeeded_ = true;
    }
    std::vector<Monitor> monitors;
    {
        const std::scoped_lock lock(layoutMutex_);
        monitors = monitors_;
    }
    listener().onLayoutChanged(size, monitors);
}

void ClientSession::readClipboard() {
    reader_.skip(3);
    const std::uint32_t length = reader_.u32();
    if (length > options_.maxClipboard) {
        // Large text is not an attack. Ignore it and keep the connection.
        return reader_.skip(length);
    }
    listener().onClipboard(latin1ToUtf8(reader_.string(length, length, "the clipboard")));
}

// --- Messages to the server ---

bool ClientSession::sendPeerMessage(bool (PeerChannel::*take)(ByteWriter&)) {
    const std::scoped_lock lock(peerMutex_);
    ByteWriter message;
    if (!(peer_.get()->*take)(message)) return false;
    send(message);
    return true;
}

void ClientSession::sendPeerMessages() {
    try {
        while (sendPeerMessage(&PeerChannel::take)) {}
    } catch (const NetworkError&) {
        // The thread of run() finds the same failure and reports it.
    }
}

PeerFiles* ClientSession::files() noexcept { return &peer_->files(); }

RecordingNotice ClientSession::announceRecording(bool on) {
    return peer_->announceRecording(on);
}

void ClientSession::setPrinter(Printer printer) { peer_->setPrinter(std::move(printer)); }

bool ClientSession::doSendChat(std::string_view text) { return peer_->sendChat(text, {}); }

void ClientSession::doSendKey(std::uint32_t keysym, bool down) {
    send(ByteWriter().u8(kKeyEvent).u8(down ? 1 : 0).pad(2).u32(keysym));
}

void ClientSession::doSendPointer(Point position, std::uint8_t buttons) {
    send(ByteWriter().u8(kPointerEvent).u8(buttons)
             .u16(clampToU16(position.x)).u16(clampToU16(position.y)));
}

void ClientSession::doSendClipboard(std::string_view text) {
    const std::string latin1 = utf8ToLatin1(text);
    send(ByteWriter().u8(kClientCutText).pad(3)
             .u32(static_cast<std::uint32_t>(latin1.size())).text(latin1));
}

void ClientSession::doRequestDesktopSize(Size size) {
    const auto width = clampToU16(size.width);
    const auto height = clampToU16(size.height);
    Monitor monitor;
    {
        // Keep the identity of the first screen, as the protocol tells.
        const std::scoped_lock lock(layoutMutex_);
        if (!monitors_.empty()) monitor = monitors_.front();
    }
    monitor.area = {0, 0, width, height};
    ByteWriter message;
    message.u8(kSetDesktopSize).pad(1).u16(width).u16(height).u8(1).pad(1);
    putMonitor(message, monitor);
    send(message);
}

}  // namespace solidvnc::rfb
