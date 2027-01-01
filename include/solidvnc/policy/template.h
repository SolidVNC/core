// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <span>
#include <string>
#include <vector>

#include "solidvnc/policy/policy.h"

namespace solidvnc::policy {

/** The type of the values of a setting. */
enum class ValueType {
    Switch,  ///< "on" or "off".
    Number,
    Text,
    Choice,  ///< One of some texts.
};

/** The description of a setting, for the editor of the administrator. */
struct Setting {
    std::string name;
    std::string help;
    ValueType type = ValueType::Text;
    int minimum = 0;  ///< The limits of a number.
    int maximum = 0;
    std::vector<std::string> choices = {};
};

/** The two files that the Group Policy editor of Windows needs. */
struct Template {
    std::string admx;  ///< The settings.
    std::string adml;  ///< The text in English.
};

/**
 * Make the files for the Group Policy editor. Thus a program can make them from
 * its own table, and they are always complete.
 * @param program   The program.
 * @param settings  All settings that can have a policy.
 */
Template makeTemplate(Program program, std::span<const Setting> settings);

}  // namespace solidvnc::policy
