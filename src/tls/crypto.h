// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <psa/crypto.h>

#include <span>
#include <string>
#include <string_view>

#include "solidvnc/base/identity.h"

namespace solidvnc::tls {

/**
 * Prepare Mbed TLS for use. Call this function before all other Mbed TLS functions.
 * @throws EncryptionError  The system has no source of secure random numbers.
 */
void useCrypto();

/**
 * Stop if a function of Mbed TLS failed.
 * @param result  The result of the function. 0 and more is correct.
 * @param action  The action that failed, for the error message.
 * @throws EncryptionError  The function failed.
 */
void check(int result, const char* action);

/**
 * Fill a buffer with secure random numbers from the operating system.
 * @param out  The destination.
 * @return False if the system has no source.
 */
bool systemRandom(std::span<unsigned char> out);

/**
 * Make the identity of a server.
 * @param certificate  The bytes of the certificate or of the public key.
 * @param subject      The name in the certificate.
 */
ServerIdentity makeIdentity(std::span<const unsigned char> certificate, std::string subject);

}  // namespace solidvnc::tls
