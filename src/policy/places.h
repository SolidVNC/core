// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The places of the policies. Each operating system has its own file with these functions.
#pragma once

#include <string>
#include <vector>

#include "solidvnc/policy/policy.h"

namespace solidvnc::policy {

/**
 * Get the places that can have policies. The first one is the strongest.
 * @param program  The program.
 */
std::vector<std::string> places(Program program);

/**
 * Read the policies in one place.
 * @param place  A key of the registry, or a file.
 * @return The settings. They are empty if the system does not have the place.
 * @throws PolicyError  A policy is not correct, or the program cannot read it.
 */
Policy readPlace(const std::string& place);

}  // namespace solidvnc::policy
