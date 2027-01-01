// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace solidvnc::rdp {

/** The number of the clipboard format CF_UNICODETEXT of Windows. */
inline constexpr std::uint32_t kUnicodeTextFormat = 13;

/**
 * Change UTF-8 text to the clipboard text of Windows: UTF-16, with CR LF at
 * the end of a line and a 0 at the end.
 * @param text  The UTF-8 text.
 */
std::vector<std::uint8_t> toWindowsText(std::string_view text);

/**
 * Change the clipboard text of Windows to UTF-8, with LF at the end of a line.
 * @param data  The bytes of the UTF-16 text. The text stops at a 0.
 */
std::string fromWindowsText(std::span<const std::uint8_t> data);

}  // namespace solidvnc::rdp
