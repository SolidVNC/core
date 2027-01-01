// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/policy/policy.h"

#include <algorithm>

#include "places.h"
#include "solidvnc/base/text.h"

namespace solidvnc::policy {

Policy Policy::parse(std::string_view text) {
    Policy policy;
    for (int number = 1; !text.empty(); ++number) {
        const std::size_t end = std::min(text.find('\n'), text.size());
        const std::string_view line = trim(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
        if (line.empty() || line.front() == '#') continue;
        try {
            const std::size_t sign = line.find('=');
            if (sign == line.npos) throw PolicyError("The character \"=\" is missing.");
            policy.add(trim(line.substr(0, sign)), trim(line.substr(sign + 1)));
        } catch (const PolicyError& error) {
            throw PolicyError("Line " + std::to_string(number) + ": " + error.what());
        }
    }
    return policy;
}

void Policy::add(std::string_view name, std::string_view value) {
    std::string key(name);
    for (char& letter : key) {
        if (letter >= 'A' && letter <= 'Z') letter = static_cast<char>(letter - 'A' + 'a');
    }
    const auto isGood = [](char letter) {
        return (letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9') || letter == '-';
    };
    if (key.empty() || !std::ranges::all_of(key, isGood)) {
        throw PolicyError("\"" + std::string(name) + "\" is not the name of a setting.");
    }
    if (value.find_first_of(std::string_view("\r\n\0", 3)) != value.npos) {
        throw PolicyError("The policy \"" + key + "\" must be one line of text.");
    }
    if (!values_.emplace(key, value).second) throw PolicyError("There are two policies with the name \"" + key + "\".");
}

void Policy::addMissing(const Policy& weaker) { values_.insert(weaker.values_.begin(), weaker.values_.end()); }

const std::string* Policy::find(std::string_view name) const {
    const auto found = values_.find(name);
    return found != values_.end() ? &found->second : nullptr;
}

Policy systemPolicy(Program program) {
    Policy policy;
    for (const std::string& place : places(program)) {
        try {
            policy.addMissing(readPlace(place));
        } catch (const PolicyError& error) {
            throw PolicyError(place + ": " + error.what());
        }
    }
    return policy;
}

}  // namespace solidvnc::policy
