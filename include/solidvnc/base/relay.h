// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include "solidvnc/base/stream.h"

namespace solidvnc {

/**
 * Join two connections. The data that comes from one goes to the other one.
 * The function returns when one side closes its connection or fails. It then
 * stops the two connections.
 * @param first   One connection.
 * @param second  The other connection.
 */
void relay(Stream& first, Stream& second);

}  // namespace solidvnc
