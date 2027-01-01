// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>

namespace solidvnc::tls {

/**
 * Tell if the system can supply secure random numbers. Programs for DOS and the
 * classic Mac OS must
 * ask this before an encrypted connection: these systems have no source.
 * docs/encryption.md tells the method.
 * @return Always true on other systems.
 */
bool randomReady();

/**
 * Use the time of a key or of a mouse movement as a source of random numbers.
 * Call this function immediately for each event until randomReady() is true.
 * The function does nothing on other systems.
 * @param value  The key, or the position of the mouse.
 * @return The part of the necessary random bits that the program has, from 0 to 1.
 */
double addRandomEvent(std::uint32_t value);

}  // namespace solidvnc::tls
