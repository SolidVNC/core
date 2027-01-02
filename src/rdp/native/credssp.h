// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Network Level Authentication (NLA). The client proves that it knows the
// password, and that the server at the end of the TLS connection is the one
// that it signs in to. Only then it sends the password. The specification is
// MS-CSSP.
#pragma once

#include <string>

#include "pdu.h"
#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/session.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::rdp {

/**
 * Sign in with NLA. For an account of a domain, the system selects the method
 * if it can, for example Kerberos. All other accounts use our own NTLM.
 * @param reader     Reads from the encrypted connection.
 * @param writer     Writes to the encrypted connection.
 * @param publicKey  The SubjectPublicKeyInfo of the certificate of the server.
 * @param user       The account.
 * @param host       The name of the server, as the user typed it. Kerberos needs it.
 * @throws AuthenticationError  The server did not accept the account.
 * @throws EncryptionError      The server did not prove that it has the key.
 */
void signInWithNla(ByteReader& reader, OutputStream& writer, ByteView publicKey,
                   const Credentials& user, const std::string& host);

}  // namespace solidvnc::rdp
