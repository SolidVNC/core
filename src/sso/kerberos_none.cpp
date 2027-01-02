// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// For the systems without Kerberos, for example DOS.
#include "kerberos_context.h"

namespace solidvnc::sso {

std::unique_ptr<KerberosContext> openKerberosClient(const std::string&, const SignInBinding&) { return nullptr; }
std::unique_ptr<KerberosContext> openPasswordClient(const std::string&, const std::string&, const PasswordAccount&) {
    return nullptr;
}
std::unique_ptr<KerberosContext> openKerberosServer(const SignInBinding&) { return nullptr; }

}  // namespace solidvnc::sso
