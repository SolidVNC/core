// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/peer_files.h"

#include <algorithm>

#include "solidvnc/base/unicode.h"

namespace solidvnc {
namespace {

constexpr std::size_t kMaxName = 1024;

/**
 * Change the letters A to Z to small letters.
 * @param text  The text.
 */
std::string toLower(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return result;
}

/**
 * Tell if Windows uses a name for a device. An extension does not change this.
 * @param part  The name of a file or a folder.
 */
bool isDevice(std::string_view part) {
    std::string name = toLower(part.substr(0, part.find('.')));
    while (!name.empty() && name.back() == ' ') name.pop_back();
    for (const char* const device : {"con", "prn", "aux", "nul", "conin$", "conout$", "clock$"}) {
        if (name == device) return true;
    }
    if (!name.starts_with("com") && !name.starts_with("lpt")) return false;
    const std::string number = name.substr(3);
    // Windows also uses the small digits 1, 2 and 3.
    return (number.size() == 1 && number[0] >= '0' && number[0] <= '9') || number == "\xC2\xB9" ||
           number == "\xC2\xB2" || number == "\xC2\xB3";
}

/**
 * Tell if the name of one file or folder is safe.
 * @param part  The name, without a "/".
 */
bool isSafePart(std::string_view part) {
    // This also refuses "." and "..".
    return !part.empty() && part.back() != '.' && part.back() != ' ' && !isDevice(part);
}

}  // namespace

bool isSafeFileName(std::string_view name) {
    const bool correct = name.size() <= kMaxName && std::ranges::none_of(name, [](char c) {
        return static_cast<unsigned char>(c) < 0x20 || c == 0x7F || c == '\\' || c == ':';
    });
    if (!correct || wideToUtf8(utf8ToWide(name)) != name) return false;
    for (std::size_t start = 0;;) {
        const std::size_t end = name.find('/', start);
        if (!isSafePart(name.substr(start, end - start))) return false;
        if (end == name.npos) return true;
        start = end + 1;
    }
}

}  // namespace solidvnc
