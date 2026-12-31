// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/rdp/client_session.h"

#include "engine.h"

namespace solidvnc::rdp {

ClientSession::ClientSession(const Endpoint& server, SessionListener& listener,
                             ClientOptions options)
    : Session(listener), engine_(std::make_unique<Engine>(*this, server, options)) {}

ClientSession::~ClientSession() = default;

Feature ClientSession::features() const noexcept { return engine_->features(); }

void ClientSession::open() { engine_->connect(); }

void ClientSession::step() { engine_->wait(); }

void ClientSession::interrupt() noexcept { engine_->abort(); }

void ClientSession::finish() noexcept { engine_->disconnect(); }

void ClientSession::doSendKey(std::uint32_t keysym, bool down) {
    engine_->post([this, keysym, down] { engine_->sendKey(keysym, down); });
}

void ClientSession::doSendPointer(Point position, std::uint8_t buttons) {
    engine_->post([this, position, buttons] { engine_->sendPointer(position, buttons); });
}

void ClientSession::doSendClipboard(std::string_view text) {
    engine_->post([this, copy = std::string(text)] { engine_->sendClipboard(copy); });
}

void ClientSession::doRequestDesktopSize(Size size) {
    engine_->post([this, size] { engine_->requestDesktopSize(size); });
}

}  // namespace solidvnc::rdp
