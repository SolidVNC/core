// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <unistd.h>

#include <cerrno>
#include <optional>
#include <string>

#include "solidvnc/base/files.h"
#include "solidvnc/policy/policy.h"

namespace solidvnc::policy {

/**
 * Read a file with policies.
 * @param path  The file.
 * @return The contents, or nothing if there is no file.
 * @throws PolicyError  The program cannot read the file, or cannot tell if there is one.
 */
inline std::optional<std::string> fileText(const std::string& path) {
    const std::optional<std::string> text = readFile(path);
    if (text) return text;
    // Other errors, such as a directory that is closed for the user, can hide a policy.
    const bool missing = ::access(path.c_str(), F_OK) != 0 && (errno == ENOENT || errno == ENOTDIR);
    if (!missing) throw PolicyError("The program cannot read the file.");
    return std::nullopt;
}

}  // namespace solidvnc::policy
