// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "gateway_messages.h"
#include "solidvnc/base/tcp_stream.h"
#include "solidvnc/p2p/gateway.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::p2p {

/**
 * An encrypted connection to the gateway.
 *
 * One thread calls open() and receive(). All threads can call send() after
 * open(), and shutdown() at any time.
 */
class GatewayLink {
public:
    /**
     * Prepare a connection.
     * @param options  The settings. They must exist longer than the link.
     */
    explicit GatewayLink(const GatewayOptions& options);
    ~GatewayLink();
    GatewayLink(const GatewayLink&) = delete;
    GatewayLink& operator=(const GatewayLink&) = delete;

    /**
     * Connect, and examine the gateway.
     * @throws Error  The connection failed.
     */
    void open();

    /**
     * Wait for a message that is not about the link itself.
     * @param timeout  The maximum time. The link ends after it.
     * @throws Error  The connection ended, or the gateway sent an ERROR message.
     */
    GatewayMessage receive(std::chrono::milliseconds timeout);

    /**
     * Wait for a message without a limit. The link ends if the gateway gives no sign of life.
     * @throws Error  The connection ended, or the gateway sent an ERROR message.
     */
    GatewayMessage receive();

    /**
     * Send a message.
     * @param message  The words.
     */
    void send(const GatewayMessage& message);

    /** End the connection. */
    void shutdown() noexcept;

    /** Get the settings for a direct connection, with the servers of the gateway. */
    const DirectOptions& direct() const { return direct_; }

private:
    using Clock = std::chrono::steady_clock;

    /** The function of the thread that sends the signs of life and ends a dead connection. */
    void keep();

    /**
     * Set the time when the link ends without a message.
     * @param timeout  The time from now, or nothing for no limit.
     */
    void setLimit(std::optional<std::chrono::milliseconds> timeout);

    /**
     * Wait for a message.
     * @param timeout  The time limit after each sign of life.
     * @param renew    True if a sign of life starts the time again.
     */
    GatewayMessage receive(std::chrono::milliseconds timeout, bool renew);

    const GatewayOptions& options_;
    DirectOptions direct_;
    std::atomic<bool> stopped_{false};

    std::mutex mutex_;  ///< Protects the members below.
    std::condition_variable changed_;
    std::unique_ptr<TcpStream> tcp_;
    bool opened_ = false;    ///< The link can send signs of life.
    bool timedOut_ = false;
    Clock::time_point limit_;

    std::unique_ptr<tls::TlsStream> tls_;
    std::optional<GatewayReader> reader_;
    std::thread keeper_;
};

}  // namespace solidvnc::p2p
