// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/ica/client_session.h"

#include <chrono>
#include <mutex>
#include <stdexcept>

#include "commands.h"
#include "input.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"
#include "thinwire.h"
#include "transport.h"

namespace solidvnc::ica {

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
        SecurityInfo security{"No encryption"};
        if (transport_.encrypted()) security = {"Citrix Basic encryption, which is not safe", 0, true};
        if (!listener_.onSecurity(security)) {
            throw CancelledError("The user did not accept the security of the server.");
        }
        transport_.start();
        transport_.send({kResume});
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
    if (options.colors != 16 && options.colors != 256) {
        throw std::invalid_argument("A Citrix screen can only have 16 or 256 colors.");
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
