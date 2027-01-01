// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <unistd.h>

#include <optional>
#include <string>

#include "solidvnc/base/files.h"
#include "solidvnc/policy/policy.h"

namespace solidvnc::policy {

/**
 * Read a file with policies.
 * @param path  The file.
 * @return The contents, or nothing if there is no file.
 * @throws PolicyError  There is a file, but the program cannot read it.
 */
inline std::optional<std::string> fileText(const std::string& path) {
    std::optional<std::string> text = readFile(path);
    if (!text && ::access(path.c_str(), F_OK) == 0) throw PolicyError("The program cannot read the file.");
    return text;
}

}  // namespace solidvnc::policy
