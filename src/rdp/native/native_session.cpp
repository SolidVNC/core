// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/rdp/native_session.h"

#include <stdexcept>
#include <utility>

#include "desktop.h"
#include "solidvnc/base/text.h"
#include "transport.h"

namespace solidvnc::rdp {

/** The connection, and the session that uses it. */
struct NativeSession::Parts {
    /** The arguments are those of the session. */
    Parts(std::unique_ptr<Stream> stream, std::string name, SessionListener& listener,
          const ClientOptions& settings)
        : options(settings),
          transport(std::move(stream)),
          desktop(transport, listener, settings, std::move(name)) {}

    ClientOptions options;
    Transport transport;
    Desktop desktop;
};

NativeSession::NativeSession(std::unique_ptr<Stream> stream, std::string name,
                             SessionListener& listener, const ClientOptions& options)
    : Session(listener) {
    const Size size = options.desktopSize;
    if (size.width < 1 || size.height < 1 || size.width > 0xFFFF || size.height > 0xFFFF) {
        throw std::invalid_argument("The size of the RDP screen is not correct.");
    }
    parts_ = std::make_unique<Parts>(std::move(stream), std::move(name), listener, options);
}

NativeSession::~NativeSession() = default;

Feature NativeSession::features() const noexcept { return parts_->desktop.features(); }

void NativeSession::open() {
    setState(SessionState::Authenticating);
    Credentials credentials = parts_->transport.secure(listener(), parts_->options);
    parts_->desktop.open(credentials);
    wipe(credentials.password);
}

void NativeSession::step() { parts_->desktop.step(); }

void NativeSession::interrupt() noexcept { parts_->transport.shutdown(); }

void NativeSession::doSendKey(std::uint32_t keysym, bool down) {
    parts_->desktop.sendKey(keysym, down);
}

void NativeSession::doSendPointer(Point position, std::uint8_t buttons) {
    parts_->desktop.sendPointer(position, buttons);
}

void NativeSession::doSendClipboard(std::string_view text) {
    parts_->desktop.sendClipboard(text);
}

void NativeSession::doRequestDesktopSize(Size size) { parts_->desktop.requestSize(size); }

}  // namespace solidvnc::rdp
