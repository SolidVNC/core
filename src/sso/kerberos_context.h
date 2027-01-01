// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The functions that each system supplies for Kerberos.
#pragma once

#include <memory>
#include <span>
#include <string>
#include <vector>

#include "solidvnc/base/error.h"
#include "solidvnc/sso/kerberos.h"

namespace solidvnc::sso {

/** The service in the names of the accounts, for example "vnc/server.example.com". */
inline constexpr const char* kKerberosService = "vnc";

/** One side of a Kerberos sign-in. */
class KerberosContext {
public:
    virtual ~KerberosContext() = default;

    /**
     * Read a token of the other side.
     * @param token  The token. It is empty at the start of the client side.
     * @return The token for the other side. It is empty if there is no more data.
     * @throws AuthenticationError  The token is not correct, or there is no ticket.
     */
    virtual std::vector<std::uint8_t> next(std::span<const std::uint8_t> token) = 0;

    /** Tell if this side has all of the data that it needs. */
    bool complete() const noexcept { return complete_; }

    /** Get the user of the client. Call this function on the server side, at the end. */
    virtual KerberosUser user() const = 0;

protected:
    bool complete_ = false;
};

/**
 * Start the client side.
 * @param host     The name of the server.
 * @param binding  The binding.
 * @return The object, or null if the system has no Kerberos.
 */
std::unique_ptr<KerberosContext> openKerberosClient(const std::string& host, const SignInBinding& binding);

/**
 * Start the server side.
 * @param binding  The binding.
 * @return The object, or null if the system has no Kerberos that examines the binding.
 */
std::unique_ptr<KerberosContext> openKerberosServer(const SignInBinding& binding);

}  // namespace solidvnc::sso
