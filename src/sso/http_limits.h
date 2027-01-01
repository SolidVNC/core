// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The values that all types of HttpClient share.
#pragma once

#include <chrono>
#include <cstddef>

namespace solidvnc::sso {

inline constexpr std::size_t kMaxHttpBody = 1024 * 1024;
inline constexpr std::chrono::milliseconds kHttpTimeout = std::chrono::seconds(15);
inline constexpr const char* kHttpUserAgent = "SolidVNC";

}  // namespace solidvnc::sso
