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

/**
 * Give a file a new name in the same folder. The function replaces the
 * target. std::rename() gives the system a target without its folder, and the
 * classic Mac OS does not accept that.
 * @param from  The old path.
 * @param to    The new path.
 * @return False if the function failed.
 */
bool renameFile(const std::string& from, const std::string& to);

}  // namespace solidvnc::mac
