// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// For the systems without a library for web requests, for example DOS.
#include "solidvnc/sso/http.h"

namespace solidvnc::sso {

std::unique_ptr<HttpClient> makeHttpClient() { return nullptr; }

}  // namespace solidvnc::sso
