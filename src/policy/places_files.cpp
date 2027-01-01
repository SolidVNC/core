// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The policies are in text files that only the administrator can write.
#include "file_text.h"
#include "places.h"

namespace solidvnc::policy {

std::vector<std::string> places(Program program) {
    return {std::string("/etc/solidvnc/policy/") + (program == Program::Server ? "server" : "client") + ".conf"};
}

Policy readPlace(const std::string& place) { return Policy::parse(fileText(place).value_or("")); }

}  // namespace solidvnc::policy
