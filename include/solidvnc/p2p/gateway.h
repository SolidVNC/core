// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Two computers find each other through a gateway, and then make a
// direct connection. docs/gateway.md tells how the gateway operates.
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "solidvnc/base/endpoint.h"
#include "solidvnc/base/identity.h"
#include "solidvnc/p2p/direct_connection.h"

namespace solidvnc::p2p {

inline constexpr std::uint16_t kGatewayPort = 5990;

/** The settings of the connection to a gateway. */
struct GatewayOptions {
    Endpoint gateway;  ///< The usual port is kGatewayPort.
    std::string accessKey;  ///< The UTF-8 key that the gateway asks for. Empty for a gateway without a key.

    /**
     * Tells if the gateway is the correct one. The connection fails if the
     * function gives false or is empty. It runs in the thread of the connection,
     * and must not wait for a person: the gateway waits for 10 seconds only.
     */
    std::function<bool(const ServerIdentity&)> trust;

    DirectOptions direct;  ///< The gateway can add more STUN and TURN servers.
    std::chrono::milliseconds timeout = std::chrono::seconds(15);    ///< The time for each answer.
    std::chrono::milliseconds keepAlive = std::chrono::seconds(60);  ///< The time between two signs of life.
};

/**
 * Change the code that a user wrote to its usual form, without spaces and hyphens.
 * @param text  A one-time code with 9 digits, or a permanent code with 16 letters and digits.
 * @throws std::invalid_argument  The text is not a code.
 */
std::string parseGatewayCode(std::string_view text);

/**
 * Put hyphens in a code, so that a person can read it aloud.
 * @param code  The code in its usual form.
 */
std::string formatGatewayCode(std::string_view code);

/**
 * Make the secret of a new computer. The gateway calculates the permanent code
 * from it, thus keep it secret and do not change it.
 */
std::string createGatewaySecret();

/** The state of a GatewayHost, for the user. */
struct GatewayState {
    bool connected = false;     ///< The gateway has the codes now.
    std::string permanentCode;  ///< In the usual form, or empty.
    std::string oneTimeCode;    ///< In the usual form, or empty.
    std::string problem;        ///< The cause if there is no connection.

    bool operator==(const GatewayState&) const = default;
};

/** A connection from a client that used the gateway. */
struct GatewayVisitor {
    std::unique_ptr<DirectConnection> connection;  ///< Null after stop().
    bool byOneTimeCode = false;
};

/**
 * The side of the server computer. It waits at the gateway for clients.
 * If the connection to the gateway fails, it tries again until stop().
 */
class GatewayHost {
public:
    /**
     * Start to wait.
     * @param options    The settings.
     * @param secret     From createGatewaySecret(), or empty for no permanent code.
     * @param onChanged  Gets each new state. It runs in a thread of this object, and it must
     *                   not wait and not delete this object. It can be empty.
     */
    GatewayHost(GatewayOptions options, std::string secret, std::function<void(const GatewayState&)> onChanged);
    ~GatewayHost();
    GatewayHost(const GatewayHost&) = delete;
    GatewayHost& operator=(const GatewayHost&) = delete;

    /**
     * Ask for a new one-time code, or remove the current one. Each code is
     * good for one client. The state gives the code.
     * @param on  True for a new code.
     */
    void useOneTimeCode(bool on);

    /** Wait for a client. Only one thread at a time can call this function. */
    GatewayVisitor accept();

    /** Stop accept() and the connection to the gateway. Any thread can call this function. */
    void stop() noexcept;

private:
    class Worker;
    std::unique_ptr<Worker> worker_;
};

/** The side of the client. An object makes one connection. */
class GatewayClient {
public:
    /**
     * Prepare a connection.
     * @param options  The settings.
     */
    explicit GatewayClient(GatewayOptions options);
    ~GatewayClient();
    GatewayClient(const GatewayClient&) = delete;
    GatewayClient& operator=(const GatewayClient&) = delete;

    /**
     * Connect to the computer with a code. The result does not encrypt the
     * data. Use TLS in it, and examine the identity of the server.
     * @param code  The code, as the user wrote it.
     * @throws std::invalid_argument  The text is not a code.
     * @throws RefusedError           No computer has the code, or the computer refused.
     * @throws CancelledError         shutdown() occurred.
     * @throws Error                  A different cause. The message is for the user.
     */
    std::unique_ptr<DirectConnection> connect(std::string_view code);

    /** Stop connect(). Any thread can call this function. */
    void shutdown() noexcept;

private:
    class Worker;
    std::unique_ptr<Worker> worker_;
};

}  // namespace solidvnc::p2p
