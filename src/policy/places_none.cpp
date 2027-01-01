// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// This system has no policies for a program like SolidVNC.
#include "places.h"

namespace solidvnc::policy {

std::vector<std::string> places(Program) { return {}; }
Policy readPlace(const std::string&) { return {}; }

}  // namespace solidvnc::policy
