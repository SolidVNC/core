// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Functions for the classic Mac OS. The header files of its Toolbox use many
// short names, thus only classic_mac.cpp includes them.
#pragma once

#include <string>

namespace solidvnc::mac {

/** Get the folder for the settings of all programs, with "/" between the names. */
std::string preferencesFolder();

/** Get the folder that shows on the desktop. */
std::string desktopFolder();

}  // namespace solidvnc::mac
