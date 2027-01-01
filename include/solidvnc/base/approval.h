// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The questions that each protocol asks the user before the sign-in. The
// sequence is: the security, the identity, the credentials.
#pragma once

#include "solidvnc/base/session.h"

namespace solidvnc {

/**
 * Ask the user if the protection is sufficient.
 * @param listener        Asks the user.
 * @param security        The protection of the connection.
 * @param minimumKeyBits  The smallest key that the settings permit.
 * @throws EncryptionError  The key is smaller than the settings permit.
 * @throws CancelledError   The user did not accept the protection.
 */
void approveSecurity(SessionListener& listener, const SecurityInfo& security, int minimumKeyBits);

/**
 * Ask the user if this is the correct server.
 * @param listener  Asks the user.
 * @param identity  The identity of the server.
 * @throws CancelledError  The user did not accept the identity.
 */
void approveIdentity(SessionListener& listener, const ServerIdentity& identity);

/**
 * Get the credentials from the user.
 * @param listener  Asks the user.
 * @param request   The data that the server wants.
 * @throws CancelledError  The user gave no credentials.
 */
Credentials askCredentials(SessionListener& listener, const CredentialRequest& request);

}  // namespace solidvnc
