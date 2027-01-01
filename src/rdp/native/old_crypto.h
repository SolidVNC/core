// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The old algorithms that the NTLM sign-in of Windows uses. They are not safe
// for other purposes. With NLA, all of their results go through TLS.
#pragma once

#include <array>
#include <cstdint>
#include <initializer_list>

#include "pdu.h"

namespace solidvnc::rdp {

/** The result of MD4, MD5 and HMAC-MD5. */
using Hash128 = std::array<std::uint8_t, 16>;

/**
 * Calculate an MD4 value (RFC 1320).
 * @param data  The data.
 */
Hash128 md4(ByteView data);

/**
 * Calculate an MD5 value (RFC 1321) of some parts that follow each other.
 * @param parts  The parts.
 */
Hash128 md5(std::initializer_list<ByteView> parts);

/**
 * Calculate an HMAC-MD5 value (RFC 2104) of some parts that follow each other.
 * @param key    The key, with a maximum of 64 bytes.
 * @param parts  The parts.
 */
Hash128 hmacMd5(ByteView key, std::initializer_list<ByteView> parts);

/** The RC4 cipher. The encryption and the decryption are the same. */
class Rc4 {
public:
    /**
     * Start a stream.
     * @param key  The key. It must not be empty.
     */
    explicit Rc4(ByteView key);

    /**
     * Encrypt or decrypt the next bytes.
     * @param data  The bytes. The result replaces them.
     */
    void apply(std::span<std::uint8_t> data);

private:
    std::array<std::uint8_t, 256> state_;
    std::uint8_t i_ = 0;
    std::uint8_t j_ = 0;
};

}  // namespace solidvnc::rdp
