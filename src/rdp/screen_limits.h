// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <algorithm>

#include "solidvnc/base/geometry.h"

namespace solidvnc::rdp {

/**
 * Get the nearest size that the display channel permits. The width is even.
 * @param size  The size that the user wants.
 */
constexpr Size permittedDesktop(Size size) {
    constexpr int kMinimum = 200;
    constexpr int kMaximum = 8192;
    return {std::clamp(size.width, kMinimum, kMaximum) & ~1,
            std::clamp(size.height, kMinimum, kMaximum)};
}

}  // namespace solidvnc::rdp
