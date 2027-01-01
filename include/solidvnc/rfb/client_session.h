// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/fair_mutex.h"
#include "solidvnc/base/session.h"
#include "solidvnc/base/stream.h"
#include "solidvnc/rfb/compression.h"
#include "solidvnc/video/video_codec.h"

namespace solidvnc::rfb {

class Connection;
class Decoder;
class PeerChannel;
class SecurityMethod;

/** The settings of a VNC client session. */
struct ClientOptions {
    /** True if other clients can stay connected to the server. */
    bool shared = true;

    /**
     * The encodings to offer, with the best one first. An empty list offers
     * all of the encodings in the default sequence.
     */
    std::vector<std::int32_t> encodings;

    /**
     * The smallest encryption key to accept, in bits. 0 also permits
     * connections without encryption. 256 is the setting "Require 256-bit
     * encryption".
     */
    int minimumKeyBits = 0;

    /**
     * Tell if the server must have a certificate. This is necessary for
     * safe encryption, thus each limit for the key also asks for it.
     */
    bool requireIdentity() const noexcept { return minimumKeyBits > 0; }

    /**
     * The memory for the zstd compression, in bytes. The server uses the same
     * amount or less. With less than 256 KB, the client does not offer zstd.
     */
    std::uint64_t compressionMemory = kDefaultCompressionMemory;

    /**
     * The functions between two SolidVNC computers that the viewer has, for
     * example Feature::Chat. They need encryption. Session::features() tells
     * if the server also has them and permits them.
     */
    Feature features = Feature::None;

    /**
     * The video functions, for example video::systemCodec(). They must exist
     * longer than the session. Null is for no H.264. The list of encodings has
     * no effect on it.
     */
    const video::VideoCodec* video = nullptr;

    /** The maximum number of pixels of the remote picture. */
    std::uint64_t maxPixels = 64ULL * 1024 * 1024;

    /** The maximum length of clipboard text from the server, in bytes. */
    std::uint32_t maxClipboard = 1024 * 1024;
};

/** A session with a VNC server. It uses the RFB protocol of RFC 6143. */
class ClientSession final : public Session {
public:
    /**
     * Make a session.
     * @param stream    The connection to the server.
     * @param listener  Receives the events. It must exist longer than the session.
     * @param options   The settings.
     * @throws std::invalid_argument  The options have an unknown encoding.
     */
    ClientSession(std::unique_ptr<Stream> stream, SessionListener& listener,
                  ClientOptions options = {});
    ~ClientSession() override;

    Feature features() const noexcept override;
    PeerFiles* files() noexcept override;
    RecordingNotice announceRecording(bool on) override;
    void setPrinter(Printer printer) override;

protected:
    void open() override;
    void step() override;
    void interrupt() noexcept override;
    void finish() noexcept override;
    void doSendKey(std::uint32_t keysym, bool down) override;
    void doSendPointer(Point position, std::uint8_t buttons) override;
    void doSendClipboard(std::string_view text) override;
    void doRequestDesktopSize(Size size) override;
    bool doSendChat(std::string_view text) override;

private:
    /** The protocol versions with different handshakes. */
    enum class Version { V3_3, V3_7, V3_8 };

    /** Do the version messages. */
    void negotiateVersion();

    /** Select a security method and sign in. */
    void authenticate();

    /** Read the methods of the server and select one. */
    SecurityMethod& selectSecurity();

    /** Read the SecurityResult message. */
    void readSecurityResult();

    /** Read the reason text of a refusal. */
    std::string readReason();

    /** Send the ClientInit message and use the ServerInit message. */
    void initialize();

    /** Send the SetEncodings message. */
    void sendEncodings();

    /** Read a FramebufferUpdate message. */
    void readUpdate();

    /**
     * Read one rectangle of an update.
     * @param area      The rectangle.
     * @param encoding  The encoding number.
     */
    void readRectangle(const Rect& area, std::int32_t encoding);

    /**
     * Add a rectangle to the areas that changed in this update.
     * @param area  The rectangle.
     */
    void addDamage(const Rect& area);

    /**
     * Read the shape of the mouse pointer.
     * @param area  The hot spot and the size.
     */
    void readCursor(const Rect& area);

    /**
     * Read the screens of the server.
     * @param area  The cause, the status and the size.
     */
    void readExtendedSize(const Rect& area);

    /** Read the ServerCutText message. */
    void readClipboard();

    /**
     * Change the size of the local picture.
     * @param size  The new size.
     */
    void resize(Size size);

    /** Ask the server for the changes, or for the full picture after a new size. */
    void requestUpdate();

    /**
     * Send one message. Any thread can call this function.
     * @param message  The message.
     */
    void send(const ByteWriter& message);

    /**
     * Send one message of the channel to the other SolidVNC computer.
     * @param take  Gets the message from the channel.
     * @return False if there is no message.
     */
    bool sendPeerMessage(bool (PeerChannel::*take)(ByteWriter&));

    /** Send all messages of the channel, for a thread of the program. */
    void sendPeerMessages();

    std::unique_ptr<Connection> connection_;
    ByteReader& reader_;
    ClientOptions options_;
    Version version_ = Version::V3_8;
    std::vector<std::unique_ptr<SecurityMethod>> security_;
    std::vector<std::unique_ptr<Decoder>> decoders_;

    Framebuffer picture_;
    std::vector<Rect> damage_;
    bool fullUpdateNeeded_ = true;
    bool videoOffered_ = false;  ///< The server can send video.

    /** Protects monitors_, which the resize function reads in other threads. */
    mutable std::mutex layoutMutex_;
    std::vector<Monitor> monitors_;
    std::atomic<bool> canResize_{false};

    std::unique_ptr<PeerChannel> peer_;
    FairMutex peerMutex_;       ///< Keeps the sequence of the messages of the channel.
    bool peerOffered_ = false;  ///< The server knows that this client has the channel.
};

}  // namespace solidvnc::rfb
