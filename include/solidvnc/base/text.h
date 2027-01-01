// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace solidvnc {

/**
 * Remove the spaces and the ends of lines at the start and at the end.
 * @param text  The text.
 */
std::string_view trim(std::string_view text);

/**
 * Change Latin-1 text to UTF-8.
 * @param text  The Latin-1 text.
 */
std::string latin1ToUtf8(std::string_view text);

/**
 * Change UTF-8 text to Latin-1. A character that Latin-1 does not have, or
 * a sequence that is not correct, becomes a question mark.
 * @param text  The UTF-8 text.
 */
std::string utf8ToLatin1(std::string_view text);

/**
 * Change bytes to base64url text without padding (RFC 4648).
 * @param data  The bytes.
 */
std::string toBase64Url(std::span<const std::uint8_t> data);

/**
 * Change base64url text without padding to bytes.
 * @param text  The text.
 * @return The bytes, or nothing if the text is not correct.
 */
std::optional<std::vector<std::uint8_t>> fromBase64Url(std::string_view text);

/**
 * Write zeros on a secret text and make it empty.
 * @param secret  The text, for example a password.
 */
void wipe(std::string& secret) noexcept;

}  // namespace solidvnc
