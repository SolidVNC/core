// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/ica/client_session.h"

#include <chrono>
#include <mutex>
#include <stdexcept>

#include "commands.h"
#include "input.h"
#include "solidvnc/base/approval.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"
#include "thinwire.h"
#include "transport.h"

namespace solidvnc::ica {

namespace {

/**
 * Make the data of the credentials command.
 * @param credentials  The credentials. The user name can start with the domain
 *                     and a backslash.
 */
Bytes describeCredentials(const Credentials& credentials) {
    constexpr std::size_t kHeaderSize = 12;
    std::string user = utf8ToLatin1(credentials.userName);
    std::string domain;
    if (const std::size_t end = user.find('\\'); end != std::string::npos) {
        domain = user.substr(0, end);
        user.erase(0, end + 1);
    }
    Bytes positions;
    std::string texts;
    for (const std::string& text : {user, domain, utf8ToLatin1(credentials.password)}) {
        const std::size_t position = text.empty() ? 0 : kHeaderSize + texts.size();
        // Each byte of a position has a 0 after it.
        positions.insert(positions.end(), {static_cast<std::uint8_t>(position), 0,
                                           static_cast<std::uint8_t>(position >> 8), 0});
        if (!text.empty()) texts += text + '\0';
    }
    Bytes data{2, 1};  // An answer, and the version of the format.
    data.insert(data.end(), positions.begin(), positions.end());
    data.insert(data.end(), texts.begin(), texts.end());
    return data;
}

}  // namespace

/** The parts of a session, and the events that go from one part to the next. */
class ClientSession::Core final : public CommandListener, public ThinwireListener {
public:
    /**
     * Connect the parts.
     * @param stream    The connection to the server.
     * @param listener  Receives the events of the session.
     * @param options   The settings.
     */
    Core(std::unique_ptr<Stream> stream, SessionListener& listener, ClientOptions options)
        : listener_(listener),
          options_(std::move(options)),
          transport_(std::move(stream)),
          channel_(transport_, *this),
          decoder_(channel_, *this) {
        transport_.onIdle([this] { update(); });
    }

    /** Do the handshake, and wait for the size of the screen. */
    void open() {
        transport_.open({utf8ToLatin1(options_.clientName), options_.screen, options_.colors,
                         kCacheSize},
                        options_.basicKey);
        security_ = {"No encryption"};
        if (transport_.encrypted()) security_ = {"Citrix Basic encryption, which is not safe", 0, true};
        approveSecurity(listener_, security_, 0);
        transport_.start();
        while (picture_.size().area() == 0) decoder_.step();
    }

    /** Do one drawing command. */
    void step() {
        // A server that always draws does not let the transport become idle.
        constexpr auto kMaxDelay = std::chrono::milliseconds(40);
        try {
            decoder_.step();
        } catch (const ServerClosedError&) {
            update();  // The user must see the last picture, which can have a message.
            throw;
        }
        if (decoder_.damaged() && Clock::now() - lastUpdate_ > kMaxDelay) update();
    }

    /** Stop the connection. */
    void shutdown() noexcept { transport_.shutdown(); }

    /**
     * Send a key.
     * @param keysym  The X11 key symbol.
     * @param down    True if the key goes down.
     */
    void sendKey(std::uint32_t keysym, bool down) {
        const std::scoped_lock lock(inputMutex_);
        send(keyboard_.key(keysym, down));
    }

    /**
     * Send the mouse data.
     * @param position  The position.
     * @param buttons   The buttons that are down.
     */
    void sendPointer(Point position, std::uint8_t buttons) {
        const std::scoped_lock lock(inputMutex_);
        send(mouse_.move(position, buttons, screen_));
    }

    void onBeep() override { listener_.onBell(); }

    void onCredentialsRequest() override {
        const Credentials credentials = askCredentials(listener_, {security_, true});
        transport_.send(makeCommand(kCredentials, describeCredentials(credentials)));
    }

    void onAnswer(const Bytes& answer) override {
        transport_.send(makeCommand(kPictureAnswer, answer));
    }

    void onScreen(Size size) override {
        if (size.area() > options_.maxPixels) throw LimitError("The remote screen is too large.");
        {
            const std::scoped_lock lock(inputMutex_);
            screen_ = size;
        }
        picture_.resize(size);
        listener_.onLayoutChanged(size, {});
    }

    void onPointer(const CursorImage& pointer) override { listener_.onCursor(pointer); }

private:
    using Clock = std::chrono::steady_clock;

    /** Give the changes of the picture to the listener. */
    void update() {
        if (!decoder_.damaged()) return;
        listener_.onUpdate(picture_, decoder_.render(picture_));
        lastUpdate_ = Clock::now();
    }

    /**
     * Send commands if there are some.
     * @param commands  The commands.
     */
    void send(Bytes commands) {
        if (!commands.empty()) transport_.send(std::move(commands));
    }

    SessionListener& listener_;
    ClientOptions options_;
    SecurityInfo security_;
    Transport transport_;
    PictureStream channel_;
    Thinwire decoder_;
    Framebuffer picture_;
    Clock::time_point lastUpdate_;

    std::mutex inputMutex_;  ///< Protects the members below.
    Keyboard keyboard_;
    Mouse mouse_;
    Size screen_;
};

ClientSession::ClientSession(std::unique_ptr<Stream> stream, SessionListener& listener,
                             ClientOptions options)
    : Session(listener) {
    const Size screen = options.screen;
    if (screen.width < 1 || screen.height < 1 || screen.width > 0xFFFF || screen.height > 0xFFFF) {
        throw std::invalid_argument("The size of the Citrix screen is not correct.");
    }
    if (options.colors != 16 && options.colors != 256 && options.colors != 1 << 15 &&
        options.colors != 1 << 24) {
        throw std::invalid_argument("The number of colors of the Citrix screen is not correct.");
    }
    core_ = std::make_unique<Core>(std::move(stream), listener, std::move(options));
}

ClientSession::~ClientSession() = default;

void ClientSession::open() { core_->open(); }

void ClientSession::step() { core_->step(); }

void ClientSession::interrupt() noexcept { core_->shutdown(); }

void ClientSession::doSendKey(std::uint32_t keysym, bool down) { core_->sendKey(keysym, down); }

void ClientSession::doSendPointer(Point position, std::uint8_t buttons) {
    core_->sendPointer(position, buttons);
}

}  // namespace solidvnc::ica
