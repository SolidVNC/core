// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "desktop.h"

#include <algorithm>
#include <utility>

#include "license.h"
#include "mcs.h"
#include "../pointer.h"
#include "solidvnc/tls/random.h"
#include "solidvnc/tls/tls_stream.h"

#include <cstdlib>

namespace solidvnc::rdp {
namespace {

constexpr auto kMaxDelay = std::chrono::milliseconds(40);

/** The picture messages. The short packets have the same numbers for these. */
enum class UpdateType : std::uint16_t { Orders = 0, Bitmap = 1, Palette = 2, Synchronize = 3 };

/** The other updates of the short packets (MS-RDPBCGR 2.2.9.1.2.1). */
enum class FastType {
    HiddenPointer = 5,
    DefaultPointer = 6,
    PointerPosition = 8,
    ColorPointer = 9,
    CachedPointer = 10,
    NewPointer = 11,
    LargePointer = 12,
};

/** The codes that tell why the server ends a session (MS-RDPBCGR 2.2.5.1.1). */
struct KnownEnd {
    std::uint32_t code;
    EndReason reason;
    const char* message;
};

constexpr KnownEnd kKnownEnds[] = {
    {0x01, EndReason::ServerClosed, "An administrator closed the session."},
    {0x02, EndReason::ServerClosed, "An administrator signed out the session."},
    {0x03, EndReason::ServerClosed, "The server closed the session because nobody used it."},
    {0x04, EndReason::ServerClosed, "The time for the session is at its end."},
    {0x05, EndReason::ServerClosed, "A different computer took the session."},
    {0x07, EndReason::Refused, "The server refused the connection."},
    {0x09, EndReason::AuthenticationFailed,
     "The account has no permission for remote connections."},
    {0x0A, EndReason::AuthenticationFailed, "The server wants the user name and the password again."},
    {0x0B, EndReason::ServerClosed, "The remote user closed the session."},
    {0x0C, EndReason::ServerClosed, "The remote user signed out."},
    {0x102, EndReason::Refused, "The server has no Remote Desktop licenses."},
};

/**
 * Examine the drawing commands. The client permits none of them, but some servers
 * still send commands that do not draw. xrdp sends its colors with 256 colors.
 * @param in     The commands.
 * @param count  Their number.
 * @throws ProtocolError  A command draws, thus the picture would be incorrect.
 */
void ignoreOrders(PduReader in, int count) {
    constexpr int kSecondary = 3;       ///< A command for a cache.
    constexpr int kAlternate = 2;       ///< The class has the type in the other 6 bits.
    constexpr int kFrameMarker = 0x0D;
    constexpr int kColorTable = 1;
    for (; count > 0; --count) {
        const int control = in.u8();
        const int kind = control & 3;
        if (kind == kAlternate && control >> 2 == kFrameMarker) {
            in.skip(4);
            continue;
        }
        const std::size_t size = in.u16();
        in.skip(2);
        if (kind != kSecondary || in.u8() != kColorTable) {
            throw ProtocolError("The RDP server sent a refused drawing command.");
        }
        in.skip(size + 7);  // The length does not include the 6 bytes before and these 7 bytes.
    }
}

/** Get the value of an enumeration for a comparison with a number. */
template <class Enum>
constexpr int number(Enum value) {
    return static_cast<int>(value);
}

}  // namespace

Desktop::Desktop(Transport& transport, SessionListener& listener, const ClientOptions& options,
                 std::string name)
    : transport_(transport), listener_(listener), options_(options), name_(std::move(name)),
      clipboard_(transport, [&listener](const std::string& text) { listener.onClipboard(text); },
                 options.maxClipboard),
      dynamic_(transport),
      channels_{&clipboard_, &dynamic_} {
    if (options.sound) {
        const auto play = [&listener](const SoundFormat& format,
                                      std::span<const std::int16_t> samples) {
            listener.onSound(format, samples);
        };
        sound_.emplace(transport, dynamic_, play);
        channels_.insert(channels_.end(), {&sound_->usual, &sound_->devices});
    }
    if (std::getenv("PROBE_STATIC")) channels_.erase(channels_.begin() + 1);  // TEMPORARY
    share_.desktopSize = options.desktopSize;
}

void Desktop::open(const Credentials& credentials) {
    joinChannels();
    Bytes info = makeClientInfo(credentials, options_.sound);
    send(info);
    std::fill(info.begin(), info.end(), std::uint8_t{0});
    getLicense(credentials.userName);
    listener_.onNameChanged(name_);
    try {
        while (!active_) usePacket();
    } catch (const ServerClosedError&) {
        explainEnd();
        throw;
    }
    // A viewer changes the keys of the number pad itself, thus the server needs Num Lock.
    transport_.sendPacket(makeLockPacket());
}

void Desktop::joinChannels() {
    /** Wait for an answer of the MCS layer. */
    const auto receive = [&] {
        const Packet packet = transport_.receive();
        if (packet.fast) throw ProtocolError("The RDP server sent a picture at an incorrect time.");
        return packet.data;
    };
    ClientDescription client{options_.desktopSize, options_.colorBits, transport_.protocol(),
                             options_.clientName, {}};
    for (const VirtualChannel* channel : channels_) client.channels.push_back(channel->request());
    transport_.send(makeConnectInitial(client));
    const Channels channels = readConnectResponse(receive(), channels_.size());
    channel_ = channels.session;
    transport_.send(makeErectDomain());
    transport_.send(makeAttachUser());
    share_.user = readAttachUser(receive());
    /** Join a channel. */
    const auto join = [&](std::uint16_t channel) {
        transport_.send(makeJoin(share_.user, channel));
        checkJoin(receive(), channel);
    };
    join(share_.user);
    join(channel_);
    for (std::size_t i = 0; i < channels_.size(); ++i) {
        const std::uint16_t channel = channels.others[i];
        channels_[i]->open(share_.user, channel);
        if (channel != 0) join(channel);
    }
}

void Desktop::getLicense(const std::string& user) {
    constexpr std::uint16_t kLicensePacket = 0x80;  ///< The type in the security header.
    LicenseRandom random;
    tls::randomBytes(random.client);
    tls::randomBytes(random.secret);
    License license(user, options_.clientName, random);
    while (!license.complete()) {
        const Packet packet = transport_.receive();
        if (packet.fast) throw ProtocolError("The RDP server sent a picture at an incorrect time.");
        const ChannelData message = readChannelData(packet.data);
        if (message.channel == 0) throw RefusedError("The RDP server refused the session.");
        if (message.channel != channel_) continue;
        PduReader in(message.data);
        const std::uint16_t flags = in.u16();
        in.skip(2);
        if ((flags & kLicensePacket) == 0) {
            throw ProtocolError("The RDP server did not answer about the license.");
        }
        const Bytes answer = license.answer(in.rest());
        if (!answer.empty()) send(PduWriter().le32(kLicensePacket).add(answer).data());
    }
}

void Desktop::send(ByteView message) {
    transport_.send(makeChannelData(share_.user, channel_, message));
}

void Desktop::step() {
    try {
        usePacket();
    } catch (const ServerClosedError&) {
        update();  // The user must see the last picture, which can have a message.
        explainEnd();
        throw;
    }
    // A server that always draws must not delay the picture.
    if (!transport_.buffered() || Clock::now() - lastUpdate_ > kMaxDelay) update();
}

void Desktop::explainEnd() const {
    if (errorInfo_ == 0) return;
    for (const KnownEnd& known : kKnownEnds) {
        if (known.code == errorInfo_) throw Error(known.reason, known.message);
    }
    throw ServerClosedError("The server closed the session (code " + std::to_string(errorInfo_) +
                            ").");
}

void Desktop::usePacket() {
    const Packet packet = transport_.receive();
    if (packet.fast) return useFastUpdates(PduReader(packet.data));
    const ChannelData message = readChannelData(packet.data);
    if (message.channel == 0) throw ServerClosedError("The server closed the connection.");
    if (message.channel == channel_) return useShares(PduReader(message.data));
    for (VirtualChannel* const channel : channels_) {
        if (channel->id() == message.channel) return channel->receive(PduReader(message.data));
    }
}

void Desktop::useShares(PduReader in) {
    constexpr std::uint16_t kFlowMark = 0x8000;  ///< An old message without a use.
    while (in.left() >= 6) {
        const std::uint16_t size = in.u16();
        if (size == kFlowMark) return;
        if (size < 6) throw ProtocolError("A message of the RDP server is too short.");
        PduReader share = in.part(std::min<std::size_t>(size - 2, in.left()));
        const auto type = static_cast<ShareType>(share.u16() & 15);
        share.skip(2);
        switch (type) {
            case ShareType::DemandActive: activate(share); break;
            case ShareType::DeactivateAll: active_ = false; break;
            case ShareType::Data: useData(share); break;
            case ShareType::Redirect:
                throw UnsupportedError("The server wants to send you to a different computer. "
                                       "SolidVNC cannot do this yet.");
            default: break;
        }
    }
}

void Desktop::activate(PduReader in) {
    constexpr std::uint16_t kBitmapFunctions = 2;
    constexpr std::uint16_t kInputFunctions = 13;
    constexpr std::uint16_t kFastInput = 0x28;
    share_.shareId = in.u32();
    const std::uint16_t nameSize = in.u16();
    in.skip(2);
    in.skip(nameSize);
    const std::uint16_t count = in.u16();
    in.skip(2);
    bool fastInput = false;
    for (int i = 0; i < count; ++i) {
        const std::uint16_t type = in.u16();
        const std::uint16_t size = in.u16();
        if (size < 4) throw ProtocolError("The settings of the RDP server are not correct.");
        PduReader item = in.part(size - 4);
        if (type == kBitmapFunctions) {
            share_.colorBits = item.u16();
            item.skip(6);
            share_.desktopSize.width = item.u16();
            share_.desktopSize.height = item.u16();
        } else if (type == kInputFunctions) {
            fastInput = (item.u16() & kFastInput) != 0;
        }
    }
    const Size size = share_.desktopSize;
    if (size.area() == 0 || size.area() > options_.maxPixels) {
        throw LimitError("The screen of the server is too large.");
    }
    if (!fastInput) throw UnsupportedError("The RDP server is too old.");

    send(makeConfirmActive(share_));
    for (const Bytes& message : makeStart(share_)) send(message);
    fragments_.clear();
    if (size == picture_.size()) return;
    damage_.clear();  // The areas are for the old size.
    picture_.resize(size);
    listener_.onLayoutChanged(size, {});
}

void Desktop::useData(PduReader in) {
    constexpr std::uint8_t kCompressed = 0x20;
    in.skip(4 + 2 + 2);
    const auto type = static_cast<ShareDataType>(in.u8());
    if (in.u8() & kCompressed) throw ProtocolError("The RDP server used a refused compression.");
    in.skip(2);
    switch (type) {
        case ShareDataType::Update: useUpdate(in); break;
        case ShareDataType::Pointer: usePointer(in); break;
        case ShareDataType::PlaySound: listener_.onBell(); break;
        case ShareDataType::FontMap: active_ = true; break;  // This is the last message of the start.
        case ShareDataType::ErrorInfo: errorInfo_ = in.u32(); break;
        default: break;
    }
}

void Desktop::useFastUpdates(PduReader in) {
    /** The position of a part in its update. */
    enum Part { kSingle = 0, kLast = 1, kFirst = 2, kNext = 3 };
    while (in.left() > 0) {
        const std::uint8_t header = in.u8();
        if (header >> 6 != 0) throw ProtocolError("The RDP server used a refused compression.");
        const int type = header & 15;
        const int part = header >> 4 & 3;
        const PduReader data = in.part(in.u16());
        if (part == kSingle) {
            useFastUpdate(type, data);
            continue;
        }
        if (part == kFirst) fragments_.clear();
        if (fragments_.size() + data.left() > kMaxUpdate) {
            throw LimitError("An update of the RDP server is too large.");
        }
        fragments_.insert(fragments_.end(), data.rest().begin(), data.rest().end());
        if (part == kLast) {
            useFastUpdate(type, PduReader(fragments_));
            fragments_.clear();
        }
    }
}

void Desktop::useFastUpdate(int type, PduReader in) {
    using Form = PointerCache::Form;
    if (type == number(UpdateType::Synchronize)) return;
    if (type <= number(UpdateType::Palette)) {
        // Only the drawing commands do not repeat the type.
        if (type != number(UpdateType::Orders)) return useUpdate(in);
        const int count = in.u16();
        return ignoreOrders(in, count);
    }
    switch (static_cast<FastType>(type)) {
        case FastType::HiddenPointer: listener_.onCursor({}); break;
        case FastType::DefaultPointer: listener_.onCursor(arrowPointer()); break;
        case FastType::PointerPosition: break;  // The mouse of the user does not move.
        case FastType::CachedPointer: listener_.onCursor(pointers_.get(in.u16())); break;
        case FastType::ColorPointer:
            listener_.onCursor(pointers_.add(in, Form::Color, palette_));
            break;
        case FastType::NewPointer:
            listener_.onCursor(pointers_.add(in, Form::New, palette_));
            break;
        case FastType::LargePointer:
            listener_.onCursor(pointers_.add(in, Form::Large, palette_));
            break;
        default: throw ProtocolError("The RDP server sent a refused type of update.");
    }
}

void Desktop::useUpdate(PduReader in) {
    switch (static_cast<UpdateType>(in.u16())) {
        case UpdateType::Bitmap: return drawBitmaps(in);
        case UpdateType::Palette: {
            in.skip(2);
            const std::uint32_t count = in.u32();
            if (count > palette_.size()) throw ProtocolError("The RDP server sent too many colors.");
            for (std::uint32_t i = 0; i < count; ++i) {
                const ByteView color = in.take(3);
                palette_[i] = Pixel{color[0]} << 16 | Pixel{color[1]} << 8 | color[2];
            }
            return;
        }
        case UpdateType::Orders: {
            in.skip(2);
            const int count = in.u16();
            in.skip(2);
            return ignoreOrders(in, count);
        }
        default: return;
    }
}

void Desktop::drawBitmaps(PduReader& in) {
    constexpr int kCompressed = 1;
    constexpr int kNoHeader = 0x400;
    constexpr int kMaxPadding = 64;  ///< A bitmap can be a little larger than its area.
    const Size screen = picture_.size();
    for (int count = in.u16(); count > 0; --count) {
        const int left = in.u16();
        const int top = in.u16();
        const int right = in.u16();
        const int bottom = in.u16();
        Bitmap bitmap;
        bitmap.size.width = in.u16();
        bitmap.size.height = in.u16();
        bitmap.colorBits = in.u16();
        const int flags = in.u16();
        bitmap.data = in.take(in.u16());
        bitmap.compressed = (flags & kCompressed) != 0;
        if (bitmap.compressed && !(flags & kNoHeader)) {
            if (bitmap.data.size() < 8) throw ProtocolError("A bitmap of the RDP server is too short.");
            bitmap.data = bitmap.data.subspan(8);
        }
        if (bitmap.size.width > screen.width + kMaxPadding ||
            bitmap.size.height > screen.height + kMaxPadding) {
            throw ProtocolError("A bitmap of the RDP server is larger than the screen.");
        }
        const Rect area = Rect{left, top, std::min(right - left + 1, bitmap.size.width),
                               std::min(bottom - top + 1, bitmap.size.height)}
                              .intersect({0, 0, screen.width, screen.height});
        if (area.empty()) continue;
        const std::vector<Pixel>& pixels = decoder_.decode(bitmap, palette_);
        for (int y = 0; y < area.height; ++y) {
            std::copy_n(pixels.begin() + static_cast<std::ptrdiff_t>(y) * bitmap.size.width,
                        area.width, picture_.row(area.y + y) + area.x);
        }
        damage_.push_back(area);
    }
}

void Desktop::usePointer(PduReader in) {
    /** The types of the messages (MS-RDPBCGR 2.2.9.1.1.4). */
    enum class Type : std::uint16_t { System = 1, Position = 3, Color = 6, Cached = 7, New = 8 };
    constexpr std::uint32_t kHidden = 0;
    const auto type = static_cast<Type>(in.u16());
    in.skip(2);
    switch (type) {
        case Type::System: listener_.onCursor(in.u32() == kHidden ? CursorImage{} : arrowPointer()); break;
        case Type::Cached: listener_.onCursor(pointers_.get(in.u16())); break;
        case Type::Color:
            listener_.onCursor(pointers_.add(in, PointerCache::Form::Color, palette_));
            break;
        case Type::New:
            listener_.onCursor(pointers_.add(in, PointerCache::Form::New, palette_));
            break;
        default: break;
    }
}

void Desktop::update() {
    if (damage_.empty()) return;
    listener_.onUpdate(picture_, damage_);
    damage_.clear();
    lastUpdate_ = Clock::now();
}

void Desktop::sendKey(std::uint32_t keysym, bool down) {
    const std::scoped_lock lock(inputMutex_);
    const std::vector<KeyEvent> events = keys_.translate(keysym, down);
    if (!events.empty()) transport_.sendPacket(makeKeyPacket(events));
}

void Desktop::sendPointer(Point position, std::uint8_t buttons) {
    const std::scoped_lock lock(inputMutex_);
    const std::vector<MouseEvent> events = mouse_.translate(position, buttons);
    if (!events.empty()) transport_.sendPacket(makeMousePacket(events));
}

}  // namespace solidvnc::rdp
