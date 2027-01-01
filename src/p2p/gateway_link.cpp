// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "gateway_link.h"

#include <algorithm>
#include <span>

#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"

namespace solidvnc::p2p {

GatewayLink::GatewayLink(const GatewayOptions& options) : options_(options), direct_(options.direct) {}

GatewayLink::~GatewayLink() {
    shutdown();
    if (keeper_.joinable()) keeper_.join();
}

void GatewayLink::open() {
    auto tcp = TcpStream::connect(options_.gateway, options_.timeout, &stopped_);
    {
        const std::scoped_lock lock(mutex_);
        tcp_ = std::move(tcp);
        if (stopped_) throw CancelledError("The user stopped the connection.");
        limit_ = Clock::now() + options_.timeout;
    }
    keeper_ = std::thread([this] { keep(); });
    try {
        tls_ = tls::TlsStream::connect(*tcp_, {});
    } catch (const Error&) {
        const std::scoped_lock lock(mutex_);
        if (stopped_) throw CancelledError("The user stopped the connection.");
        if (timedOut_) throw TimeoutError("The gateway did not answer in time.");
        throw;
    }
    // The access key and the codes are secret, thus this check must be first.
    if (!options_.trust || !options_.trust(*tls_->identity())) {
        throw EncryptionError("The identity of the gateway is not known.");
    }
    reader_.emplace(*tls_);
    const std::string& key = options_.accessKey;
    const std::span bytes(reinterpret_cast<const std::uint8_t*>(key.data()), key.size());
    send({"HELLO", std::string(kGatewayVersion), key.empty() ? std::string(kNoWord) : toBase64Url(bytes)});
    if (receive(options_.timeout).front() != "WELCOME") {
        throw ProtocolError("The gateway sent an incorrect message.");
    }
    const std::scoped_lock lock(mutex_);
    opened_ = true;
    changed_.notify_all();
}

GatewayMessage GatewayLink::receive(std::chrono::milliseconds timeout) { return receive(timeout, false); }

GatewayMessage GatewayLink::receive() {
    // One sign of life can be late or lost.
    return receive(options_.keepAlive * 5 / 2, true);
}

GatewayMessage GatewayLink::receive(std::chrono::milliseconds timeout, bool renew) {
    setLimit(timeout);
    for (;;) {
        std::optional<GatewayMessage> message;
        std::string problem = "The gateway closed the connection.";
        try {
            message = reader_->next();
        } catch (const NetworkError& error) {
            problem = error.what();
        }
        if (!message) {
            const std::scoped_lock lock(mutex_);
            if (stopped_) throw CancelledError("The user stopped the connection.");
            if (timedOut_) throw TimeoutError("The gateway did not answer in time.");
            throw NetworkError(problem);
        }
        if (message->front() == "ERROR") throwGatewayError(*message);
        if (message->front() == "SERVERS") {
            direct_ = options_.direct;
            addServers(*message, options_.gateway.host, direct_);
        } else if (message->front() != "PONG") {
            setLimit(std::nullopt);  // The caller can need time before the next message.
            return std::move(*message);
        }
        if (renew) setLimit(timeout);
    }
}

void GatewayLink::send(const GatewayMessage& message) { writeGatewayMessage(*tls_, message); }

void GatewayLink::shutdown() noexcept {
    stopped_ = true;
    const std::scoped_lock lock(mutex_);
    if (tcp_) tcp_->shutdown();
    changed_.notify_all();
}

void GatewayLink::setLimit(std::optional<std::chrono::milliseconds> timeout) {
    const std::scoped_lock lock(mutex_);
    limit_ = timeout ? Clock::now() + *timeout : Clock::time_point::max();
    changed_.notify_all();
}

void GatewayLink::keep() {
    auto ping = Clock::now() + options_.keepAlive;
    std::unique_lock lock(mutex_);
    while (!stopped_) {
        const auto now = Clock::now();
        if (now >= limit_) {
            timedOut_ = true;
            tcp_->shutdown();
            return;
        }
        if (now >= ping) {
            ping = now + options_.keepAlive;
            if (opened_) {
                lock.unlock();
                try {
                    send({"PING"});
                } catch (const Error&) {
                    return;  // receive() gets the same problem.
                }
                lock.lock();
                continue;
            }
        }
        changed_.wait_until(lock, std::min(limit_, ping));
    }
}

}  // namespace solidvnc::p2p
