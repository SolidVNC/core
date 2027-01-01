// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/sign_in.h"

#include "solidvnc/base/text.h"

namespace solidvnc {

std::string nonceText(const SignInBinding& binding) { return toBase64Url(binding); }

}  // namespace solidvnc
