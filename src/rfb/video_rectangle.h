// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The values of the Open H.264 encoding that the two sides use.
#pragma once

#include <cstdint>

namespace solidvnc::rfb {

inline constexpr std::uint32_t kResetContext = 1;      ///< Start a new video in this rectangle.
inline constexpr std::uint32_t kResetAllContexts = 2;  ///< End all videos.

}  // namespace solidvnc::rfb
