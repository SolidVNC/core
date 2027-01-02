// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include "pdu.h"
#include "solidvnc/base/session.h"

namespace solidvnc::rdp {

/** The account for the sign-in, as UTF-16 text. */
struct Account {
    Bytes domain;  ///< It can be empty.
    Bytes user;
    Bytes password;

    ~Account() { std::fill(password.begin(), password.end(), std::uint8_t{0}); }
};

/**
 * Divide the text that the user typed.
 * @param credentials  The credentials.
 */
inline Account makeAccount(const Credentials& credentials) {
    const auto [domain, user] = splitUserName(credentials.userName);
    return {toUtf16(domain), toUtf16(user), toUtf16(credentials.password)};
}

}  // namespace solidvnc::rdp
