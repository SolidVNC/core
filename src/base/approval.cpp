// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/approval.h"

#include <utility>

namespace solidvnc {

void approveSecurity(SessionListener& listener, const SecurityInfo& security, int minimumKeyBits) {
    if (security.encryptionBits < minimumKeyBits) {
        throw EncryptionError("The settings do not permit an encryption key of this size.");
    }
    if (!listener.onSecurity(security)) {
        throw CancelledError("The user did not accept the security of the connection.");
    }
}

void approveIdentity(SessionListener& listener, const ServerIdentity& identity) {
    if (!listener.onIdentity(identity)) {
        throw CancelledError("The user did not accept the identity of the server.");
    }
}

Credentials askCredentials(SessionListener& listener, const CredentialRequest& request) {
    std::optional<Credentials> answer = listener.onCredentials(request);
    if (!answer) throw CancelledError("The user gave no password.");
    return std::move(*answer);
}

}  // namespace solidvnc
