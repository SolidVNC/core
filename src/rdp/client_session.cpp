// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/rdp/client_session.h"

#include <stdexcept>
#include <utility>

#include "desktop.h"
#include "solidvnc/base/text.h"
#include "transport.h"

namespace solidvnc::rdp {
namespace {

/** The largest number of servers that send the client to the next one. */
constexpr int kMaxRedirections = 5;

}  // namespace

/** The connection, and the desktop that uses it. */
struct ClientSession::Parts {
    /** The arguments are those of the session. */
    Parts(std::unique_ptr<Stream> stream, const std::string& name, SessionListener& listener,
          const ClientOptions& options)
        : transport(std::move(stream)), desktop(transport, listener, options, name) {}

    Transport transport;
    Desktop desktop;
};

ClientSession::ClientSession(Endpoint server, Connector connector, SessionListener& listener,
                             const ClientOptions& options)
    : Session(listener), server_(std::move(server)), connector_(std::move(connector)),
      options_(options) {
    const Size size = options.desktopSize;
    if (size.width < 1 || size.height < 1 || size.width > 0xFFFF || size.height > 0xFFFF) {
        throw std::invalid_argument("The size of the RDP screen is not correct.");
    }
    if (server_.port == 0) server_.port = kDefaultPort;
}

ClientSession::ClientSession(std::unique_ptr<Stream> stream, std::string name,
                             SessionListener& listener, const ClientOptions& options)
    : ClientSession(Endpoint{std::move(name)}, Connector(), listener, options) {
    stream_ = std::move(stream);
}

ClientSession::~ClientSession() {
    if (credentials_) wipe(credentials_->password);
}

std::shared_ptr<ClientSession::Parts> ClientSession::parts() const {
    const std::scoped_lock lock(mutex_);
    return parts_;
}

Feature ClientSession::features() const noexcept {
    const auto now = parts();
    return now ? now->desktop.features() : Feature::None;
}

void ClientSession::start(std::unique_ptr<Stream> stream, const std::string& host,
                          const Redirection* redirection) {
    auto next = std::make_shared<Parts>(std::move(stream), server_.host, listener(), options_);
    {
        const std::scoped_lock lock(mutex_);
        parts_ = next;
    }
    // interrupt() possibly stopped the connection before this one.
    if (stopping()) throw CancelledError("The user stopped the connection.");
    setState(SessionState::Authenticating);
    next->transport.secure(listener(), host, options_, credentials_, redirection);
    next->desktop.open(credentials_.value_or(Credentials{}), redirection);
    if (credentials_) wipe(credentials_->password);
    credentials_.reset();
}

void ClientSession::follow(Redirection target) {
    while (connector_ && redirections_++ < kMaxRedirections) {
        std::unique_ptr<Stream> stream;
        std::string host;
        const std::vector<Endpoint> endpoints = target.endpoints(server_);
        for (auto next = endpoints.begin(); stream == nullptr; ++next) {
            try {
                stream = connector_(*next);
                host = next->host;
            } catch (const NetworkError&) {
                if (next + 1 == endpoints.end()) throw;
            }
        }
        try {
            return start(std::move(stream), host, &target);
        } catch (const RedirectError& error) {
            target = Redirection(error.target());
        }
    }
    throw RedirectError(std::move(target));
}

void ClientSession::open() {
    try {
        start(stream_ ? std::move(stream_) : connector_(server_), server_.host, nullptr);
    } catch (const RedirectError& error) {
        follow(error.target());
    }
}

void ClientSession::step() {
    try {
        parts()->desktop.step();
    } catch (const RedirectError& error) {
        follow(error.target());
        setState(SessionState::Connected);
    }
}

void ClientSession::interrupt() noexcept {
    if (const auto now = parts()) now->transport.shutdown();
}

void ClientSession::doSendKey(std::uint32_t keysym, bool down) {
    parts()->desktop.sendKey(keysym, down);
}

void ClientSession::doSendPointer(Point position, std::uint8_t buttons) {
    parts()->desktop.sendPointer(position, buttons);
}

void ClientSession::doSendClipboard(std::string_view text) {
    parts()->desktop.sendClipboard(text);
}

void ClientSession::doRequestDesktopSize(Size size) { parts()->desktop.requestSize(size); }

}  // namespace solidvnc::rdp
