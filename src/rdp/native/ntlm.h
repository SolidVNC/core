// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The client side of NTLM version 2, the usual sign-in of a Windows computer
// that is not in a domain. The specification is MS-NLMP.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "old_crypto.h"
#include "pdu.h"

namespace solidvnc::rdp {

/** The account for the sign-in. */
struct Account {
    Bytes domain;  ///< UTF-16 text. It can be empty.
    Bytes user;
    Bytes password;
};

/** The random values of one sign-in. The tests use fixed ones. */
struct NtlmRandom {
    std::array<std::uint8_t, 8> challenge;
    std::array<std::uint8_t, 16> sessionKey;
    std::uint64_t time = 0;  ///< The clock of the client, in 100 ns from the year 1601.
};

/**
 * Calculate the key of an account.
 * @param account  The account.
 */
Hash128 ntlmAccountKey(const Account& account);

/** One sign-in with NTLM, and then the encryption of messages with its keys. */
class Ntlm {
public:
    /**
     * Prepare a sign-in.
     * @param random  The random values.
     */
    explicit Ntlm(const NtlmRandom& random) : random_(random) {}

    /** Make the first message. */
    Bytes negotiate();

    /**
     * Answer the challenge of the server. seal() and unseal() are then available.
     * @param challenge  The message of the server.
     * @param account    The account.
     */
    Bytes authenticate(ByteView challenge, const Account& account);

    /**
     * Encrypt and sign a message for the server.
     * @param message  The message.
     */
    Bytes seal(ByteView message);

    /**
     * Decrypt a message of the server and examine its signature.
     * @param message  The message.
     * @throws EncryptionError  The signature is not correct.
     */
    Bytes unseal(ByteView message);

private:
    /** The keys for one direction. */
    struct Direction {
        Hash128 signKey;
        Rc4 cipher;
        std::uint32_t count = 0;  ///< The number of messages.

        /**
         * Make the signature of the next message.
         * @param message  The message without encryption.
         */
        Bytes sign(ByteView message);
    };

    /**
     * Make the keys for one direction.
     * @param direction  The words for the direction in the specification.
     */
    Direction makeDirection(const char* direction) const;

    NtlmRandom random_;
    Bytes negotiate_;
    std::optional<Direction> toServer_;
    std::optional<Direction> toClient_;
};

}  // namespace solidvnc::rdp
