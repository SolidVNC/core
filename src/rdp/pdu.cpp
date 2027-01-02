// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "pdu.h"

#include "solidvnc/base/unicode.h"

namespace solidvnc::rdp {

Bytes toUtf16(std::string_view text) {
    PduWriter out;
    for (const wchar_t unit : utf8ToWide(text)) {
        const char32_t value = static_cast<char32_t>(unit);
        // On Windows, utf8ToWide() already made the surrogate pairs.
        if (value < 0x10000) {
            out.le16(value);
        } else {
            out.le16(0xD800 + ((value - 0x10000) >> 10)).le16(0xDC00 + (value & 0x3FF));
        }
    }
    return {out.data().begin(), out.data().end()};
}

std::pair<std::string_view, std::string_view> splitUserName(std::string_view name) {
    const std::size_t mark = name.find('\\');
    if (mark == name.npos) return {{}, name};
    return {name.substr(0, mark), name.substr(mark + 1)};
}

}  // namespace solidvnc::rdp
