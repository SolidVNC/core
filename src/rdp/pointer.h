// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include "solidvnc/base/session.h"

namespace solidvnc::rdp {

/** Get an arrow. RDP servers can ask for the pointer of the client without a shape. */
const CursorImage& arrowPointer();

}  // namespace solidvnc::rdp
