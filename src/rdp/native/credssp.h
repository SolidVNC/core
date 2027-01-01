// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Network Level Authentication (NLA). The client proves that it knows the
// password, and that the server at the end of the TLS connection is the one
// that it signs in to. Only then it sends the password. The specification is
// MS-CSSP.
#pragma once

#include "ntlm.h"
#include "pdu.h"
#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::rdp {

/**
 * Sign in with NLA.
 * @param reader     Reads from the encrypted connection.
 * @param writer     Writes to the encrypted connection.
 * @param publicKey  The SubjectPublicKeyInfo of the certificate of the server.
 * @param account    The account.
 * @throws AuthenticationError  The server did not accept the account.
 * @throws EncryptionError      The server did not prove that it has the key.
 */
void signInWithNla(ByteReader& reader, OutputStream& writer, ByteView publicKey,
                   const Account& account);

}  // namespace solidvnc::rdp
