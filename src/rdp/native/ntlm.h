// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The client side of NTLM version 2, the usual sign-in of a Windows computer
// that is not in a domain. The specification is MS-NLMP.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "account.h"
#include "old_crypto.h"
#include "pdu.h"
#include "solidvnc/base/sign_in.h"

namespace solidvnc::rdp {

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
class Ntlm final : public SealedSignIn {
public:
    /**
     * Prepare a sign-in.
     * @param random   The random values.
     * @param account  The account.
     */
    Ntlm(const NtlmRandom& random, Account account) : random_(random), account_(std::move(account)) {}

    Bytes next(ByteView token) override { return token.empty() ? negotiate() : authenticate(token); }
    Bytes seal(ByteView message) override;
    Bytes unseal(ByteView message) override;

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

    /** Make the first message. */
    Bytes negotiate();

    /**
     * Answer the challenge of the server. seal() and unseal() are then available.
     * @param challenge  The message of the server.
     */
    Bytes authenticate(ByteView challenge);

    /**
     * Make the keys for one direction.
     * @param direction  The words for the direction in the specification.
     */
    Direction makeDirection(const char* direction) const;

    NtlmRandom random_;
    Account account_;
    Bytes negotiate_;
    std::optional<Direction> toServer_;
    std::optional<Direction> toClient_;
};

}  // namespace solidvnc::rdp
