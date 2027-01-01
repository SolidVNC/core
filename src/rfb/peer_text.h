// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "solidvnc/base/unicode.h"

namespace solidvnc::rfb {

/**
 * Make text that is always correct UTF-8.
 * @param data  The bytes from the other computer.
 */
inline std::string readText(std::span<const std::uint8_t> data) {
    // The change to wide text and back replaces the incorrect sequences.
    return wideToUtf8(utf8ToWide(std::string(data.begin(), data.end())));
}

}  // namespace solidvnc::rfb
