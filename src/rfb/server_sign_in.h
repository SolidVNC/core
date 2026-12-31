// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "connection.h"
#include "solidvnc/rfb/server_session.h"

namespace solidvnc::rfb {

/** Ends a connection when the client is too slow in the handshake. */
class HandshakeTimer {
public:
    /**
     * Start the timer.
     * @param limit     The time.
     * @param onExpire  The function to call in the thread of the timer.
     */
    HandshakeTimer(std::chrono::milliseconds limit, std::function<void()> onExpire);
    ~HandshakeTimer();
    HandshakeTimer(const HandshakeTimer&) = delete;
    HandshakeTimer& operator=(const HandshakeTimer&) = delete;

    /** Stop the clock, for example while a person makes a decision. */
    void pause();

    /** Start the clock again. */
    void resume();

    /** Tell if the time ended. */
    bool expired() const;

private:
    using Clock = std::chrono::steady_clock;

    /**
     * Wait for the end of the time.
     * @param onExpire  The function to call.
     */
    void wait(const std::function<void()>& onExpire);

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    Clock::duration left_;
    Clock::time_point end_;
    bool paused_ = false;
    bool stopped_ = false;
    bool expired_ = false;
    std::thread thread_;
};

/** The first part of the handshake: the version, the encryption and the sign-in. */
class ServerSignIn {
public:
    /**
     * Prepare the sign-in.
     * @param connection   The connection to the client.
     * @param credentials  The certificate of the server.
     * @param listener     Makes the decisions.
     * @param options      The settings.
     * @param timer        The clock of the handshake.
     */
    ServerSignIn(Connection& connection, const tls::Credentials& credentials,
                 ServerListener& listener, const ServerOptions& options, HandshakeTimer& timer)
        : connection_(connection), credentials_(credentials), listener_(listener),
          options_(options), timer_(timer) {}

    /**
     * Do all of the messages, up to the result of the sign-in.
     * @throws AuthenticationError  The listener refused the client.
     */
    void run();

private:
    /** Read the version of the client. */
    void readVersion();

    /** Offer the security types, and read the selection of the client. */
    std::uint32_t selectType();

    /**
     * Start the encryption, and select the method in it.
     * @return The security type for the sign-in: 1, 2 or kPlainType.
     */
    std::uint32_t startEncryption();

    /**
     * Read the sign-in data of a method, and ask the listener.
     * @param type  The security type.
     */
    Decision signIn(std::uint32_t type);

    /**
     * Send the result to the client.
     * @param decision   The result.
     * @param hasResult  False if the client does not wait for a good result.
     */
    void sendResult(const Decision& decision, bool hasResult);

    Connection& connection_;
    const tls::Credentials& credentials_;
    ServerListener& listener_;
    const ServerOptions& options_;
    HandshakeTimer& timer_;
    int minor_ = 8;  ///< The version of the client: 3, 7 or 8.
    SecurityInfo security_{"No encryption"};
};

}  // namespace solidvnc::rfb
