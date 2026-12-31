// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>

/** The numbers from the public list of RFB encodings. */
namespace solidvnc::rfb::encoding {

inline constexpr std::int32_t kRaw = 0;
inline constexpr std::int32_t kCopyRect = 1;
inline constexpr std::int32_t kRre = 2;
inline constexpr std::int32_t kHextile = 5;
inline constexpr std::int32_t kZlib = 6;
inline constexpr std::int32_t kTight = 7;
inline constexpr std::int32_t kTrle = 15;
inline constexpr std::int32_t kZrle = 16;

// These numbers do not contain pixels. They tell the server about a function.
inline constexpr std::int32_t kFirstCompressLevel = -256;  ///< Level 0. Level 9 is -247.
inline constexpr std::int32_t kDesktopSize = -223;
inline constexpr std::int32_t kLastRect = -224;
inline constexpr std::int32_t kCursor = -239;
inline constexpr std::int32_t kDesktopName = -307;
inline constexpr std::int32_t kExtendedDesktopSize = -308;

}  // namespace solidvnc::rfb::encoding
