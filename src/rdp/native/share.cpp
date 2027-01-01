// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "share.h"

#include <string_view>

namespace solidvnc::rdp {
namespace {

constexpr std::uint16_t kVersion = 0x10;  ///< The version of the share protocol.

/** The groups of functions (MS-RDPBCGR 2.2.1.13.1.1.1). */
enum class Capability : std::uint16_t {
    General = 1,
    Bitmap = 2,
    Order = 3,
    BitmapCache = 4,
    Control = 5,
    Activation = 7,
    Pointer = 8,
    Share = 9,
    Sound = 12,
    Input = 13,
    Font = 14,
    Brush = 15,
    GlyphCache = 16,
    OffscreenCache = 17,
    Channels = 20,
    LargeUpdates = 26,
    LargePointer = 27,
};

/**
 * Make a control message.
 * @param type      The type.
 * @param user      The user number of the client.
 * @param contents  The contents.
 */
Bytes makeShare(ShareType type, std::uint16_t user, const PduWriter& contents) {
    PduWriter out;
    out.le16(static_cast<std::uint32_t>(contents.size() + 6));
    out.le16(kVersion | static_cast<std::uint32_t>(type)).le16(user).add(contents.data());
    return {out.data().begin(), out.data().end()};
}

/**
 * Make a data message.
 * @param type      The type.
 * @param settings  The settings of the session.
 * @param contents  The contents.
 */
Bytes makeShareData(ShareDataType type, const ShareSettings& settings, const PduWriter& contents) {
    constexpr std::uint8_t kLowPriority = 1;
    PduWriter data;
    data.le32(settings.shareId).add({0, kLowPriority});
    data.le16(static_cast<std::uint32_t>(contents.size() + 4));
    data.u8(static_cast<std::uint8_t>(type)).pad(3);  // No compression.
    data.add(contents.data());
    return makeShare(ShareType::Data, settings.user, data);
}

/** Collects the functions of the client. */
class CapabilityList {
public:
    /**
     * Add a group.
     * @param type      The type.
     * @param contents  The contents, as the result of calls to PduWriter.
     */
    void add(Capability type, const PduWriter& contents) {
        out_.le16(static_cast<std::uint32_t>(type));
        out_.le16(static_cast<std::uint32_t>(contents.size() + 4)).add(contents.data());
        ++count_;
    }

    /** Get the number of groups. */
    std::uint32_t count() const { return count_; }

    /** Get the groups. */
    ByteView data() const { return out_.data(); }

private:
    PduWriter out_;
    std::uint32_t count_ = 0;
};

/**
 * Describe the functions of the client.
 * @param settings  The settings of the session.
 */
CapabilityList describeFunctions(const ShareSettings& settings) {
    CapabilityList list;
    // Windows, RDP 5, short packets, and bitmaps without a second header.
    list.add(Capability::General,
             PduWriter().le16(1).le16(3).le16(0x0200).zeros(4).le16(0x0405).zeros(8));
    constexpr std::uint8_t kNoAlpha = 8;  ///< And all of the color values stay exact.
    list.add(Capability::Bitmap,
             PduWriter().le16(static_cast<std::uint32_t>(settings.colorBits))
                 .le16(1).le16(1).le16(1)
                 .le16(static_cast<std::uint32_t>(settings.desktopSize.width))
                 .le16(static_cast<std::uint32_t>(settings.desktopSize.height))
                 .le16(0).le16(1).le16(1).add({0, kNoAlpha}).le16(1).le16(0));
    // No drawing commands. The server draws, and sends bitmaps.
    list.add(Capability::Order,
             PduWriter().zeros(20).le16(1).le16(20).le16(0).le16(1).le16(0).le16(0x000A)
                 .zeros(32).zeros(8).le32(480 * 480).zeros(8));
    list.add(Capability::BitmapCache, PduWriter().zeros(36));
    list.add(Capability::Control, PduWriter().zeros(4).le16(2).le16(2));
    list.add(Capability::Activation, PduWriter().zeros(8));
    list.add(Capability::Pointer, PduWriter().le16(1).le16(kPointerCacheSize).le16(kPointerCacheSize));
    list.add(Capability::Share, PduWriter().zeros(4));
    list.add(Capability::Sound, PduWriter().le16(1).le16(0));  // Beeps.
    // Scan codes, the extended mouse, short packets, characters and the second wheel.
    list.add(Capability::Input,
             PduWriter().le16(0x013D).le16(0).le32(0x0409).le32(4).le32(0).le32(12).zeros(64));
    list.add(Capability::Font, PduWriter().le16(1).le16(0));
    list.add(Capability::Brush, PduWriter().zeros(4));
    list.add(Capability::GlyphCache, PduWriter().zeros(48));
    list.add(Capability::OffscreenCache, PduWriter().zeros(8));
    list.add(Capability::Channels, PduWriter().zeros(8));
    list.add(Capability::LargeUpdates, PduWriter().le32(kMaxUpdate));
    list.add(Capability::LargePointer, PduWriter().le16(3));  // Up to 384 x 384 pixels.
    return list;
}

/** Collects input events for one short packet. */
class InputPacket {
public:
    /** The types of the events (MS-RDPBCGR 2.2.8.1.2.2). */
    enum class Event : std::uint8_t { ScanCode = 0, Mouse = 1, Locks = 3, Character = 4 };

    /**
     * Start an event.
     * @param type   The type.
     * @param flags  The flags of this type.
     * @return The destination for the data of the event.
     */
    PduWriter& add(Event type, int flags) {
        ++count_;
        events_.u8(static_cast<std::uint8_t>(static_cast<int>(type) << 5 | flags));
        return events_;
    }

    /** Get the full packet. */
    Bytes finish() const {
        constexpr std::size_t kHeaderSize = 3;
        PduWriter out;
        out.u8(static_cast<std::uint8_t>(count_ << 2));
        out.u16(static_cast<std::uint16_t>(0x8000 | (events_.size() + kHeaderSize)));
        out.add(events_.data());
        return {out.data().begin(), out.data().end()};
    }

private:
    PduWriter events_;
    int count_ = 0;
};

}  // namespace

Bytes makeClientInfo(const Credentials& credentials, bool sound) {
    constexpr std::uint32_t kInfoPacket = 0x40;  ///< The type in the security header.
    // The mouse, no Ctrl+Alt+Del, automatic sign-in, UTF-16 text, the full
    // shell, a message after the sign-in, the Windows key, sign-in errors and the wheel.
    constexpr std::uint32_t kFlags = 0x0003017B;
    constexpr std::uint32_t kNoSound = 0x00080000;
    constexpr std::uint32_t kSmoothFonts = 0x80;
    const auto [domain, user] = splitUserName(credentials.userName);
    const Bytes texts[] = {toUtf16(domain), toUtf16(user), toUtf16(credentials.password), {}, {}};
    PduWriter out;
    out.le32(kInfoPacket).le32(0).le32(kFlags | (sound ? 0 : kNoSound));
    for (const Bytes& text : texts) out.le16(static_cast<std::uint32_t>(text.size()));
    for (const Bytes& text : texts) out.add(text).le16(0);
    // The address and the directory of the client. We do not tell them.
    out.le16(2).le16(2).le16(0).le16(2).le16(0);
    out.zeros(172);  // The time zone: UTC.
    out.le32(0).le32(kSmoothFonts).le16(0);
    return {out.data().begin(), out.data().end()};
}

Bytes makeConfirmActive(const ShareSettings& settings) {
    constexpr std::uint32_t kServerUser = 0x03EA;
    constexpr std::string_view kProduct = "SOLIDVNC";
    const CapabilityList functions = describeFunctions(settings);
    PduWriter out;
    out.le32(settings.shareId).le16(kServerUser).le16(static_cast<std::uint32_t>(kProduct.size()));
    out.le16(static_cast<std::uint32_t>(functions.data().size() + 4));
    out.text(kProduct);
    out.le16(functions.count()).le16(0).add(functions.data());
    return makeShare(ShareType::ConfirmActive, settings.user, out);
}

std::vector<Bytes> makeStart(const ShareSettings& settings) {
    constexpr std::uint32_t kRequestControl = 1;
    constexpr std::uint32_t kCooperate = 4;
    constexpr std::uint32_t kServerUser = 0x03EA;
    return {
        makeShareData(ShareDataType::Synchronize, settings, PduWriter().le16(1).le16(kServerUser)),
        makeShareData(ShareDataType::Control, settings, PduWriter().le16(kCooperate).zeros(6)),
        makeShareData(ShareDataType::Control, settings, PduWriter().le16(kRequestControl).zeros(6)),
        // An empty list. It is the first part and the last part.
        makeShareData(ShareDataType::FontList, settings, PduWriter().zeros(4).le16(3).le16(50)),
    };
}

Bytes makeKeyPacket(const std::vector<KeyEvent>& events) {
    constexpr int kRelease = 1;
    constexpr int kExtended = 2;
    constexpr int kExtendedPause = 4;
    constexpr std::uint8_t kControl = 0x1D;
    constexpr std::uint8_t kNumLock = 0x45;
    using Event = InputPacket::Event;
    InputPacket packet;
    for (const KeyEvent& event : events) {
        const int release = event.down ? 0 : kRelease;
        switch (event.key.kind) {
            case Key::Kind::Position:
                packet.add(Event::ScanCode, release | (event.key.code & 0x100 ? kExtended : 0))
                    .u8(static_cast<std::uint8_t>(event.key.code));
                break;
            case Key::Kind::Character:
                packet.add(Event::Character, release).le16(event.key.code);
                break;
            case Key::Kind::Pause:
                // The sequence of this key also has its end.
                if (!event.down) break;
                for (const int part : {0, kRelease}) {
                    packet.add(Event::ScanCode, part | kExtendedPause).u8(kControl);
                    packet.add(Event::ScanCode, part).u8(kNumLock);
                }
                break;
        }
    }
    return packet.finish();
}

Bytes makeMousePacket(const std::vector<MouseEvent>& events) {
    InputPacket packet;
    for (const MouseEvent& event : events) {
        packet.add(InputPacket::Event::Mouse, 0).le16(event.flags).le16(event.x).le16(event.y);
    }
    return packet.finish();
}

Bytes makeLockPacket() {
    constexpr int kNumLock = 2;
    InputPacket packet;
    packet.add(InputPacket::Event::Locks, kNumLock);
    return packet.finish();
}

}  // namespace solidvnc::rdp
