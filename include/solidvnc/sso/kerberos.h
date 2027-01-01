// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Single sign-on with Kerberos. Windows uses SSPI, and the other systems use
// GSSAPI if it is installed. docs/sign-in.md gives the setup of the accounts.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "solidvnc/base/sign_in.h"

namespace solidvnc::sso {

/**
 * Get a ticket of the signed-in user for a server. This function can wait for the network.
 * @param host     The name of the server, as the user typed it. Never use a name from the server.
 * @param binding  CredentialRequest::binding.
 * @return The object for Credentials::token, or null if there is no ticket.
 *         Then use a different method.
 */
std::shared_ptr<TokenExchange> makeKerberosTokens(const std::string& host, const SignInBinding& binding);

/** A user whose ticket is correct. */
struct KerberosUser {
    /** The UTF-8 name: "DOMAIN\user" on Windows, and "user@REALM" on other systems. */
    std::string name;

    /**
     * The access token of the user on Windows, as a HANDLE, or null on other
     * systems. CheckTokenMembership() tells if the user is in a group.
     */
    std::shared_ptr<void> accessToken;
};

/**
 * Tell if this computer can examine tickets. If not, the server must not offer
 * Kerberos. This function does not examine the setup of the account.
 */
bool canCheckKerberos();

/**
 * Examine the ticket of a client. Any user of the realm can have a correct
 * ticket, thus the server must then examine if this user can connect.
 * @param token     SignInAttempt::token().
 * @param binding   SignInAttempt::binding().
 * @param exchange  Sends an answer and gets the next token: SignInAttempt::continueToken().
 * @throws AuthenticationError  The ticket is not correct. The message is for
 *                              the log of the server, and not for the client.
 */
KerberosUser checkKerberos(std::span<const std::uint8_t> token, const SignInBinding& binding,
                           const std::function<std::vector<std::uint8_t>(std::span<const std::uint8_t>)>& exchange);

}  // namespace solidvnc::sso
