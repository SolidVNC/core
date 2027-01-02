// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/session.h"
#include "solidvnc/base/stream.h"
#include "solidvnc/rfb/compression.h"
#include "solidvnc/rfb/server_screen.h"
#include "solidvnc/tls/tls_stream.h"
#include "solidvnc/video/video_codec.h"

namespace solidvnc::rfb {

struct Compression;
class Connection;
class DamageMap;
class Encoder;
class HandshakeTimer;
class PeerChannel;
class PixelFormat;
class VideoRate;
class VideoSender;

/** The settings of a VNC server session. */
struct ServerOptions {
    /**
     * The smallest encryption key to accept, in bits. 0 also permits clients
     * without encryption. 256 is the setting "Require 256-bit encryption".
     */
    int minimumKeyBits = 128;

    bool acceptUserName = true;      ///< Permit a user name with a password, always with encryption.
    bool acceptVncPassword = false;  ///< Permit the old method, which uses only 8 bytes.
    bool acceptNoPassword = false;   ///< Permit clients that give no password.

    /**
     * The single sign-on methods, with the best one first. Only SolidVNC
     * viewers can use them, always with encryption.
     */
    std::vector<TokenMethod> tokens;

    /**
     * The maximum time from the start to the picture. The time in
     * onSignIn() and onApprove() is not a part of it, and also not the time
     * that answerTimeout limits.
     */
    std::chrono::milliseconds handshakeTimeout = std::chrono::seconds(30);

    /**
     * The maximum time for each step of the person at the client: to examine
     * the identity of the server and to type the password, or to answer a question.
     */
    std::chrono::milliseconds answerTimeout = std::chrono::minutes(3);

    /** The maximum length of clipboard text from the client, in bytes. */
    std::uint32_t maxClipboard = 1024 * 1024;

    /**
     * The maximum memory for the zstd compression, in bytes, for each client.
     * zstd uses 2 to 12 MB more for its tables, and a client that selects a high
     * level causes the higher value. With less than 256 KB, the session does not
     * use zstd.
     */
    std::uint64_t compressionMemory = kDefaultCompressionMemory;

    /**
     * The functions between two SolidVNC computers that the server permits at
     * the start, for example Feature::Chat. They need encryption.
     * ServerSession::permit() changes them for one client.
     */
    Feature features = Feature::None;

    /**
     * The bits for the sound with two channels, in each second. 0 sends the
     * sound without compression, for a slow processor and a fast network.
     */
    int soundBitRate = kDefaultSoundBitRate;

    /**
     * The video functions, for example video::systemCodec(). They must exist
     * longer than the session. The session then sends the part of the screen
     * that plays video as H.264, if the client can read it. Null is for no video.
     */
    const video::VideoCodec* video = nullptr;
};

/** The method that a client selected for the sign-in. */
enum class SignInMethod { NoPassword, VncPassword, UserName, Kerberos, OpenIdConnect };

/** The data that a client gave for the sign-in. */
class SignInAttempt {
public:
    virtual ~SignInAttempt() = default;

    /** Get the method. */
    virtual SignInMethod method() const noexcept = 0;

    /** Get the protection of the connection. */
    virtual const SecurityInfo& security() const noexcept = 0;

    /** Get the user name as UTF-8 text. It is empty for the other methods. */
    virtual const std::string& userName() const noexcept = 0;

    /**
     * Get the password. It is empty for the other methods, because the old
     * VNC method does not send the password. Use matches() for that method.
     */
    virtual const std::string& password() const noexcept = 0;

    /**
     * Compare the password of the client with a known password.
     * @param known  The known password. The old VNC method uses only its first 8 bytes.
     * @return True if they are the same. The result is always false without a password.
     */
    virtual bool matches(std::string_view known) const = 0;

    /** Get the first token of Kerberos, or the ID token of OpenID Connect. Others have none. */
    virtual std::span<const std::uint8_t> token() const noexcept { return {}; }

    /**
     * Get the value that the token must contain. Refuse a token without it.
     * docs/sign-in.md tells where it is.
     */
    virtual SignInBinding binding() const { return {}; }

    /**
     * Answer the token, and wait for the next one of the client. Let its
     * exceptions through: they come when the connection stops.
     * @param answer  The answer, with up to kMaxToken bytes.
     * @return The next token. It is empty if the client has no more data.
     */
    virtual std::vector<std::uint8_t> continueToken(std::span<const std::uint8_t> answer) const {
        static_cast<void>(answer);
        return {};
    }

    /**
     * Ask the person at the client, for example for a code, and wait for the
     * answers. Let the exceptions through: they come when the connection stops.
     * @param questions  The questions.
     * @return One answer for each question, or nothing if the client is a
     *         different VNC program. Then refuse the client if the answer is necessary.
     */
    virtual std::optional<std::vector<std::string>> ask(const SignInQuestions& questions) const {
        static_cast<void>(questions);
        return std::nullopt;
    }
};

/** The answer to a client that wants to connect. */
struct Decision {
    bool accepted = false;
    std::string reason;  ///< The client shows this text to its user after a refusal.

    /** Accept the client. */
    static Decision accept() { return {true, {}}; }

    /**
     * Refuse the client.
     * @param reason  The text for the user of the client.
     */
    static Decision refuse(std::string reason) { return {false, std::move(reason)}; }
};

/**
 * Receives the events of a server session.
 *
 * All calls come from the thread that operates ServerSession::run().
 */
class ServerListener : public PeerListener {
public:
    /**
     * The session went to a new step.
     * @param state  The new step.
     */
    virtual void onStateChanged(SessionState state) { static_cast<void>(state); }

    /**
     * A client gave its sign-in data. The function can use much time.
     * @param attempt  The data. Do not keep the reference.
     * @return The answer. A listener without this function refuses all clients.
     */
    virtual Decision onSignIn(const SignInAttempt& attempt) {
        static_cast<void>(attempt);
        return Decision::refuse("The server accepts no connections.");
    }

    /**
     * The sign-in data is correct. The function can wait for a person who
     * permits the connection. The client gets the answer after this call.
     */
    virtual Decision onApprove() { return Decision::accept(); }

    /**
     * The client is ready.
     * @param shared  False if the client asked to disconnect the other clients.
     */
    virtual void onConnected(bool shared) { static_cast<void>(shared); }

    /**
     * The client sent a key.
     * @param keysym  The X11 key symbol.
     * @param down    True when the user pushes the key, false when the user releases it.
     */
    virtual void onKey(std::uint32_t keysym, bool down) {
        static_cast<void>(keysym);
        static_cast<void>(down);
    }

    /**
     * The client sent the mouse data.
     * @param position  The position. It is always in the picture.
     * @param buttons   The PointerButton values of the buttons that are down.
     */
    virtual void onPointer(Point position, std::uint8_t buttons) {
        static_cast<void>(position);
        static_cast<void>(buttons);
    }

    /**
     * The clipboard of the client has new text.
     * @param text  The UTF-8 text.
     */
    virtual void onClipboard(const std::string& text) { static_cast<void>(text); }

    /**
     * The client asked for a different size of the screen.
     * @param layout  The size and the screens.
     * @return True if the server will call ServerScreen::resize(), which sends
     *         the answer to the client. False to refuse.
     */
    virtual bool onResizeRequest(const ScreenLayout& layout) {
        static_cast<void>(layout);
        return false;
    }
};

/**
 * A session with a VNC client. It uses the RFB protocol of RFC 6143.
 *
 * Call run() in its own thread. After the sign-in, a second thread sends the
 * picture. A slow client gets fewer updates, and it does not stop the
 * capture or the other clients.
 */
class ServerSession final : public SessionBase, private ServerScreen::Observer {
public:
    /**
     * Make a session.
     * @param stream       The connection to the client.
     * @param screen       The picture. It must exist longer than the session. setScreen() can change it.
     * @param credentials  The certificate of the server. It must exist longer than the session.
     * @param listener     Receives the events. It must exist longer than the session.
     * @param options      The settings.
     * @throws std::invalid_argument  The options permit no sign-in method.
     */
    ServerSession(std::unique_ptr<Stream> stream, ServerScreen& screen,
                  const tls::Credentials& credentials, ServerListener& listener,
                  ServerOptions options = {});
    ~ServerSession() override;

    /**
     * Select a different picture, for a server that gives each user a desktop.
     * Only the listener can call this function, in onSignIn() or onApprove().
     * @param screen  The picture. It must exist longer than the session.
     * @throws std::logic_error  The client already has a picture.
     */
    void setScreen(ServerScreen& screen);

    /**
     * Send text for the clipboard of the client. The function does not wait.
     * @param text  The UTF-8 text.
     * @return False if there is no connection now.
     */
    bool sendClipboard(std::string_view text);

    /** Get the functions between two SolidVNC computers that are in use now. */
    Feature features() const noexcept;

    /**
     * Change the functions that this client can use. All threads can call this
     * function, and also the listener, for example in onSignIn(). The file
     * transfers in a direction that is not permitted now end, and the listener
     * of the server gets no event for them.
     * @param features  The functions.
     */
    void permit(Feature features);

    /**
     * Tell the client that the server starts or ends a recording of the session.
     * Call this function before a record::Recorder starts. The other side shows
     * it to the people there.
     * A server with more than one client must tell each of them, and also each
     * client that connects later. Immediately after the connection, the result
     * is CannotTell, because the server does not know the client. The session
     * sends the message when it can. Call the function again after some seconds
     * to get the result.
     * @param on  True before the start, false after the end.
     */
    RecordingNotice announceRecording(bool on);

    /**
     * Tell the client the network cards that can start this computer. Any
     * time is correct, because the session sends the message when it can.
     * @param cards  The cards, with up to kMaxNetworkCards. An empty list tells that the computer cannot wake.
     */
    void setNetworkCards(std::vector<NetworkCard> cards);

    /** Get the file transfers. They are in use while the session has a connection. */
    PeerFiles& files() noexcept;

    /**
     * Send a chat message. The function does not wait.
     * @param text    The UTF-8 text, with up to kMaxChat bytes.
     * @param sender  The UTF-8 name of a different client that wrote the text,
     *                with up to 255 bytes. It is empty for the person at the server.
     * @return False if the client cannot get the text now.
     */
    bool sendChat(std::string_view text, std::string_view sender = {});

    /**
     * Send the sound of this computer. The function does not wait. If the
     * network is too slow, the client does not get all of the sound.
     * @param format   The format, with 8000 to 192000 samples in each second. Use
     *                 48000 if possible, because there is no compression for some
     *                 other values, for example 44100.
     * @param samples  The samples. 10 to 20 ms for each call is best.
     * @return False if the client does not get sound now. The program can then
     *         stop to record it.
     */
    bool sendSound(const SoundFormat& format, std::span<const std::int16_t> samples);

    /**
     * Make a sound signal at the client. The function does not wait.
     * @return False if there is no connection now.
     */
    bool sendBell();

protected:
    void open() override;
    void step() override;
    void interrupt() noexcept override;
    void finish() noexcept override;
    void stateChanged(SessionState state) override;

private:
    struct Update;

    void onScreenChanged(ServerScreen::Change change, std::span<const Rect> damage) override;

    /**
     * Do a part of the protocol, and replace an error that is only an effect.
     * @param action  The part.
     */
    template <class Action>
    void guard(Action action);

    /** Read the first message of the client, and send the size and the name. */
    void initialize();

    // The messages from the client.
    void readPixelFormat();
    void readEncodings();
    void readUpdateRequest();
    void readKey();
    void readPointer();
    void readClipboard();
    void readResizeRequest();

    /** Send the changes until the session ends. This function has its own thread. */
    void sendChanges();

    /** Tell the thread that sends to look for changes. */
    void wakeSender();

    /** Tell if there is an update of the picture to send now. The caller has the lock. */
    bool canUpdate() const;

    /** Tell if there is something to send now. The caller has the lock. */
    bool canSend() const;

    /** Look for a video that started or stopped. The caller has the lock. */
    void followVideo();

    /** Take all that the session must send now. The caller has the lock. */
    Update takeUpdate();

    /** Prepare a message with the new size, if the client needs one. The caller has the lock. */
    void checkLayout();

    /**
     * Send the changes.
     * @param update  The changes.
     */
    void send(Update& update);

    /**
     * Add the new size or the answer to a resize request to an update message.
     * @param update  The changes.
     * @param out     The destination.
     */
    static void putLayout(const Update& update, ByteWriter& out);

    /**
     * Add the shape of the mouse pointer to an update message.
     * @param update  The changes.
     * @param out     The destination.
     */
    static void putCursor(const Update& update, ByteWriter& out);

    /**
     * Encode the damaged areas and send them.
     * @param update  The changes.
     * @param out     The start of the message.
     */
    void sendPixels(Update& update, ByteWriter& out);

    /**
     * Encode the video.
     * @param update  The changes. The function changes them if it cannot encode the video.
     * @return The rectangle of the video. It is empty if there is none.
     */
    ByteWriter encodeVideo(Update& update);

    ServerScreen* screen_;
    const tls::Credentials& credentials_;
    ServerListener& listener_;
    const ServerOptions options_;
    std::unique_ptr<Connection> connection_;
    std::unique_ptr<HandshakeTimer> timer_;
    bool subscribed_ = false;
    bool shared_ = true;

    std::unique_ptr<PeerChannel> peer_;
    bool peerOffered_ = false;  ///< The client has the channel. For the thread of run() only.

    // Only the thread that sends uses these objects.
    std::map<std::int32_t, std::unique_ptr<Encoder>> encoders_;
    std::vector<Pixel> pixels_;
    std::unique_ptr<VideoSender> video_;

    std::thread sender_;
    std::condition_variable wake_;
    std::mutex mutex_;  ///< Protects all of the values below.
    bool ending_ = false;
    std::exception_ptr failure_;  ///< The error that ended the thread that sends.
    std::shared_ptr<const PixelFormat> format_;
    std::int32_t encoding_ = 0;
    std::unique_ptr<Compression> compression_;
    bool knowsCursor_ = false;
    bool knowsName_ = false;
    bool knowsSize_ = false;
    bool knowsScreens_ = false;
    Size clientSize_;  ///< The size that the client has now.
    std::unique_ptr<DamageMap> damage_;
    std::unique_ptr<DamageMap> blurred_;  ///< The areas of old video, which need exact pixels.
    std::unique_ptr<VideoRate> videoRate_;  ///< The bit rate for the speed of the network.
    bool knowsVideo_ = false;
    bool videoFailed_ = false;  ///< The computer cannot encode video.
    std::optional<Rect> videoArea_;
    bool updateRequested_ = false;
    bool colorMapChanged_ = false;
    bool cursorChanged_ = false;
    bool nameChanged_ = false;
    bool layoutChanged_ = false;
    bool resizeRequested_ = false;  ///< The next new size is the answer to this client.
    bool resizeRefused_ = false;
    bool bell_ = false;
    std::optional<std::string> clipboard_;  ///< Latin-1 text.
};

}  // namespace solidvnc::rfb
