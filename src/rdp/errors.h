// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>

namespace solidvnc::rdp {

/**
 * Throw the exception for an error of FreeRDP.
 * @param code       The value of freerdp_get_last_error(). 0 is a connection that closed.
 * @param connected  True if the session was open before the error.
 */
[[noreturn]] void throwError(std::uint32_t code, bool connected);

}  // namespace solidvnc::rdp
