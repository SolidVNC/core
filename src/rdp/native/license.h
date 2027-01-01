// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The license of a client. A server for Remote Desktop Services can want one
// for each computer. Other servers only say that it is not necessary. The
// specification is MS-RDPELE.
#pragma once

#include <array>
#include <optional>
#include <string>

#include "old_crypto.h"
#include "pdu.h"

namespace solidvnc::rdp {

/** A public RSA key with little-endian numbers, as in the licensing messages. */
struct LicenseKey {
    Bytes modulus;
    std::uint32_t exponent = 0;
};

/**
 * Encrypt a number with RSA and without padding.
 * @param key    The key, with a maximum of 4096 bits.
 * @param value  The number, little-endian. It must be shorter than the modulus.
 * @return The result, with the length of the modulus.
 */
Bytes rsaEncrypt(const LicenseKey& key, ByteView value);

/** The random values of one license request. The tests use fixed ones. */
struct LicenseRandom {
    std::array<std::uint8_t, 32> client;
    std::array<std::uint8_t, 48> secret;
};

/** Gets a license from a server. */
class License {
public:
    /**
     * Prepare a request.
     * @param user      The user name, as UTF-8 text.
     * @param computer  The name of this computer. A server can count the computers with it.
     * @param random    The random values.
     */
    License(std::string user, std::string computer, const LicenseRandom& random)
        : user_(std::move(user)), computer_(std::move(computer)), random_(random) {}

    /**
     * Use a message of the server.
     * @param message  The message, without the security header.
     * @return The answer to send. It is empty if there is none.
     * @throws RefusedError  The server gives no license.
     */
    Bytes answer(ByteView message);

    /** Tell if the session can continue. */
    bool complete() const noexcept { return complete_; }

private:
    /**
     * Ask for a new license.
     * @param in  The message of the server.
     */
    Bytes request(PduReader in);

    /**
     * Prove that the client has the keys.
     * @param in  The message of the server.
     */
    Bytes prove(PduReader in) const;

    /**
     * Calculate the check value of some data.
     * @param data  The data.
     */
    Hash128 mac(ByteView data) const;

    std::string user_;
    std::string computer_;
    LicenseRandom random_;
    bool complete_ = false;
    Hash128 macKey_{};
    std::optional<Hash128> dataKey_;  ///< The client has it after its request.
};

}  // namespace solidvnc::rdp
