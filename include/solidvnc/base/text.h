// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <string>
#include <string_view>

namespace solidvnc {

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
 * Write zeros on a secret text and make it empty.
 * @param secret  The text, for example a password.
 */
void wipe(std::string& secret) noexcept;

}  // namespace solidvnc
