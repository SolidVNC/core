// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The signatures of JSON Web Signature (RFC 7518): RS256, PS256 and ES256.
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace solidvnc::sso {

/**
 * Calculate a SHA-256 value.
 * @param text  The data.
 */
std::array<std::uint8_t, 32> sha256(std::string_view text);

/**
 * Put the two numbers of an RSA key in the format for verifySignature().
 * @param modulus   The big-endian number "n".
 * @param exponent  The big-endian number "e".
 */
std::vector<std::uint8_t> makeRsaKey(std::span<const std::uint8_t> modulus, std::span<const std::uint8_t> exponent);

/**
 * Tell which type of key a signature method uses.
 * @param algorithm  The name of the method, for example "RS256".
 * @return "RSA" or "EC", or an empty text for a method that is not safe or not known.
 */
std::string_view keyType(std::string_view algorithm);

/**
 * Examine a signature.
 * @param algorithm  The name of the method.
 * @param key        The key: the DER value RSAPublicKey, or the byte 4 and the two coordinates of a P-256 point.
 * @param text       The text that the key signed.
 * @param signature  The signature.
 * @return False if the signature or the key is not correct.
 */
bool verifySignature(std::string_view algorithm, std::span<const std::uint8_t> key, std::string_view text,
                     std::span<const std::uint8_t> signature);

}  // namespace solidvnc::sso
