// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The message of a server that sends the client to a different computer. A
// group of servers uses it to divide the users, and to find the earlier session
// of a user. The specification is MS-RDPBCGR 2.2.13.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "account.h"
#include "pdu.h"
#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/endpoint.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::rdp {

/** The destination of the client, and the data for it. */
struct Redirection {
    std::uint32_t sessionId = 0;

    /** The addresses of the destination. It is empty to use the same address again. */
    std::vector<std::string> hosts;

    /** The data that a computer between the two needs to find the destination. */
    Bytes token;

    // These texts are UTF-16 with a 0 at the end, as the server sent them.
    Bytes user;
    Bytes domain;
    Bytes password;
    Bytes guid;

    /** Only the destination can read the password. The client sends it with RDSTLS. */
    bool sealed = false;

    /** The certificate of the destination (DER). It is empty if the server did not send it. */
    Bytes certificate;

    /**
     * Get the addresses to connect to, with the best one first.
     * @param server  The address of the server that sent the message.
     */
    std::vector<Endpoint> endpoints(const Endpoint& server) const;

    /**
     * Put the values of the server in the account.
     * @param account  The account that the user typed.
     */
    void change(Account& account) const;
};

/**
 * Read the message.
 * @param in  The message, from its flags.
 * @return The destination, or nothing if the client can stay.
 */
std::optional<Redirection> readRedirection(PduReader in);

/**
 * Sign in to the destination with a password that only the destination can read (RDSTLS).
 * @param reader  Reads from the encrypted connection.
 * @param writer  Writes to the encrypted connection.
 * @param target  The message of the first server.
 * @throws AuthenticationError  The destination did not accept the password.
 */
void signInWithRdstls(ByteReader& reader, OutputStream& writer, const Redirection& target);

/**
 * The server wants the client to connect to a different computer. If the
 * session cannot do this, the user sees the message.
 */
class RedirectError final : public UnsupportedError {
public:
    /**
     * Make the error.
     * @param target  The destination.
     */
    explicit RedirectError(Redirection target)
        : UnsupportedError("The server wants to send you to a different computer, and this is not possible."),
          target_(std::move(target)) {}

    /** Get the destination. */
    const Redirection& target() const noexcept { return target_; }

private:
    Redirection target_;
};

}  // namespace solidvnc::rdp
