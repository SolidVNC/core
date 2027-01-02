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
class KerberosContext : public SealedSignIn {
public:
    /** Get the user of the client. Call this function on the server side, at the end. */
    virtual KerberosUser user() const = 0;
};

/** The domain refused the password. A different method must not try it again. */
class PasswordError final : public AuthenticationError {
public:
    PasswordError() : AuthenticationError("The server did not accept the user name or the password.") {}
};

/**
 * Start the client side.
 * @param host     The name of the server.
 * @param binding  The binding.
 * @return The object, or null if the system has no Kerberos.
 */
std::unique_ptr<KerberosContext> openKerberosClient(const std::string& host, const SignInBinding& binding);

/**
 * Start the client side with a password. Refer to makePasswordSignIn() for the parameters.
 * @return The object, or null if the system cannot do this.
 * @throws PasswordError  The domain did not accept the password.
 */
std::unique_ptr<KerberosContext> openPasswordClient(const std::string& service, const std::string& host,
                                                    const PasswordAccount& account);

/**
 * Start the server side.
 * @param binding  The binding.
 * @return The object, or null if the system has no Kerberos that examines the binding.
 */
std::unique_ptr<KerberosContext> openKerberosServer(const SignInBinding& binding);

}  // namespace solidvnc::sso
