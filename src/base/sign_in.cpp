// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/sign_in.h"

namespace solidvnc {

std::string nonceText(const SignInBinding& binding) {
    constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string text;
    unsigned bits = 0;
    int count = 0;
    for (const std::uint8_t byte : binding) {
        bits = bits << 8 | byte;
        for (count += 8; count >= 6; count -= 6) text += kDigits[bits >> (count - 6) & 63];
    }
    // The last 4 bits of the 32 bytes, with 2 zero bits.
    return text + kDigits[bits << (6 - count) & 63];
}

}  // namespace solidvnc
