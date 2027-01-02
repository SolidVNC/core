// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "bitmap.h"
#include "../input.h"
#include "clipboard_channel.h"
#include "display_channel.h"
#include "graphics/graphics_channel.h"
#include "pointers.h"
#include "redirection.h"
#include "screen.h"
#include "share.h"
#include "sound_channel.h"
#include "solidvnc/base/session.h"
#include "transport.h"

namespace solidvnc::rdp {

/**
 * The session after the encryption started: the channels, the settings, the
 * picture and the input.
 */
class Desktop {
public:
    /**
     * Prepare the session.
     * @param transport  The connection. It must exist longer than this object.
     * @param listener   Receives the events.
     * @param options    The settings.
     * @param name       The name of the server, for the user.
     */
    Desktop(Transport& transport, SessionListener& listener, const ClientOptions& options,
            std::string name);

    /**
     * Start the session, and wait until the server accepts input.
     * @param credentials  The credentials of the user.
     * @param redirection  The message of the server that sent the client to this one, or null.
     * @throws RedirectError  The server wants the client to use a different computer.
     */
    void open(const Credentials& credentials, const Redirection* redirection = nullptr);

    /**
     * Wait for one packet and use it.
     * @throws RedirectError  The server wants the client to use a different computer.
     */
    void step();

    /**
     * Send a key. Any thread can call this function.
     * @param keysym  The X11 key symbol.
     * @param down    True if the key goes down.
     */
    void sendKey(std::uint32_t keysym, bool down);

    /**
     * Send the mouse data. Any thread can call this function.
     * @param position  The position in the remote picture.
     * @param buttons   The buttons that are down.
     */
    void sendPointer(Point position, std::uint8_t buttons);

    /** Get the functions that operate now. Any thread can call this function. */
    Feature features() const noexcept {
        return (clipboard_.ready() ? Feature::Clipboard : Feature::None) |
               (display_.ready() ? Feature::DesktopResize : Feature::None);
    }

    /**
     * Send text for the remote clipboard. Any thread can call this function.
     * @param text  The UTF-8 text.
     */
    void sendClipboard(std::string_view text) { clipboard_.offer(text); }

    /**
     * Ask for a new size of the remote screen. Any thread can call this function.
     * @param size  The size.
     */
    void requestSize(Size size) { display_.requestSize(size); }

private:
    /**
     * Get the channel of the session and the virtual channels.
     * @param earlierSession  The session of the user on this server, or 0.
     */
    void joinChannels(std::uint32_t earlierSession);

    /**
     * Exchange the messages about the license.
     * @param user  The user name.
     */
    void getLicense(const std::string& user);

    /**
     * Send a message on the channel of the session.
     * @param message  The message.
     */
    void send(ByteView message);

    /** Wait for a packet and use it. */
    void usePacket();

    /**
     * Use the messages of a long packet.
     * @param in  The messages.
     */
    void useShares(PduReader in);

    /**
     * Use the settings of the server, and send ours.
     * @param in  The message.
     */
    void activate(PduReader in);

    /**
     * Use a data message.
     * @param in  The message.
     */
    void useData(PduReader in);

    /**
     * Use the parts of a short packet.
     * @param in  The parts.
     */
    void useFastUpdates(PduReader in);

    /**
     * Use one complete update of a short packet.
     * @param type  The type.
     * @param in    The update.
     */
    void useFastUpdate(int type, PduReader in);

    /**
     * Use a picture message. The two types of packets have the same one.
     * @param in  The message.
     */
    void useUpdate(PduReader in);

    /**
     * Draw bitmaps.
     * @param in  The message.
     */
    void drawBitmaps(PduReader& in);

    /**
     * Use a pointer message of a long packet.
     * @param in  The message.
     */
    void usePointer(PduReader in);

    /** Throw the cause of the end, if the server told it. */
    void explainEnd() const;

    Transport& transport_;
    SessionListener& listener_;
    ClientOptions options_;
    std::string name_;
    std::uint16_t channel_ = 0;
    Screen screen_;
    ClipboardChannel clipboard_;
    DynamicChannels dynamic_;
    DisplayChannel display_{dynamic_};
    std::optional<GraphicsChannel> graphics_;  ///< Empty if the user wants less colors.

    /** The channels for the sound. The server uses one of the first two. */
    struct Sound {
        /** The arguments are those of the channels. */
        Sound(Transport& transport, DynamicChannels& channels,
              const SoundPlayer::Receiver& receiver)
            : usual(transport, receiver),
              dynamic(channels, receiver),
              devices(transport, "rdpdr") {}

        SoundChannel usual;
        DynamicSoundChannel dynamic;
        UnusedChannel devices;  ///< Old versions of Windows send no sound without this channel.
    };
    std::optional<Sound> sound_;  ///< Empty if the user does not want the sound.

    std::vector<VirtualChannel*> channels_;  ///< The channels that the client asks for.
    ShareSettings share_;
    bool active_ = false;  ///< The server accepts input.
    std::uint32_t errorInfo_ = 0;

    BitmapDecoder decoder_;
    Palette palette_{};
    PointerCache pointers_;
    Bytes fragments_;  ///< The first parts of an update that is not complete.

    std::mutex inputMutex_;  ///< Protects the members below.
    KeyTranslator keys_;
    MouseTranslator mouse_;
};

}  // namespace solidvnc::rdp
