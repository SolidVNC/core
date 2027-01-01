// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "connection.h"
#include "solidvnc/base/session.h"
#include "solidvnc/rfb/client_session.h"

namespace solidvnc::rfb {

/** The objects that a security method uses. */
struct SignIn {
    Connection& connection;
    SessionListener& listener;
    const ClientOptions& options;
    SecurityInfo security;    ///< The protection that the connection has now.
    std::string fingerprint;  ///< The certificate of the server, if it has one.
};

/** One method to sign in to a VNC server. */
class SecurityMethod {
public:
    /**
     * Make a method.
     * @param type  The number of the method in the public list.
     */
    explicit SecurityMethod(std::uint32_t type) : type_(type) {}
    virtual ~SecurityMethod() = default;

    /** Get the number of the method. */
    std::uint32_t type() const noexcept { return type_; }

    /**
     * Get the protection that the method gives, or nothing if this is not
     * known at the start. The method must then call approve() itself.
     */
    virtual std::optional<SecurityInfo> info() const = 0;

    /** Tell if servers before version 3.8 send a result for this method. */
    virtual bool alwaysHasResult() const noexcept { return true; }

    /**
     * Do the messages of the method, up to the SecurityResult message.
     * @param session  The objects of the session.
     */
    virtual void signIn(SignIn& session) = 0;

private:
    std::uint32_t type_;
};

using SecurityMethods = std::vector<std::unique_ptr<SecurityMethod>>;

/** Make the methods that the client can use, with the preferred one first. */
SecurityMethods makeSecurityMethods();

/**
 * Ask the listener if the protection is sufficient.
 * @param session  The objects of the session, with the current protection.
 * @throws EncryptionError  The key is smaller than the options permit.
 * @throws CancelledError   The user did not accept the protection.
 */
void approve(const SignIn& session);

/**
 * Calculate the answer to the challenge of the old VNC password method.
 * @param password   The password. The method uses only 8 bytes.
 * @param challenge  The challenge. The function writes the answer in its place.
 */
void answerVncChallenge(std::string_view password, std::span<std::uint8_t, 16> challenge);

}  // namespace solidvnc::rfb
