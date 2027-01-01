// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The names and the functions that are different on some operating systems.
#pragma once

#ifndef _WIN32
#include <cstdio>
#include <string>
#endif
#ifdef SOLIDVNC_CLASSIC_MAC
#include "classic_mac.h"
#endif

// Mac OS X 10.4 does not have this flag. The programs for it start other
// programs only with files that these can read.
#if !defined(_WIN32) && !defined(O_CLOEXEC)
#define O_CLOEXEC 0
#endif

#ifndef _WIN32
namespace solidvnc {

/**
 * Give a file a new name in the same folder. The function replaces the target.
 * @param from  The old path.
 * @param to    The new path.
 * @return False if the function failed.
 */
inline bool renameFile(const std::string& from, const std::string& to) {
#ifdef SOLIDVNC_CLASSIC_MAC
    return mac::renameFile(from, to);
#else
    return std::rename(from.c_str(), to.c_str()) == 0;
#endif
}

}  // namespace solidvnc
#endif
