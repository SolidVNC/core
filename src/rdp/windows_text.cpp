// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "windows_text.h"

#include "native/pdu.h"
#include "solidvnc/base/unicode.h"

namespace solidvnc::rdp {

std::vector<std::uint8_t> toWindowsText(std::string_view text) {
    std::string lines;
    lines.reserve(text.size());
    for (const char c : text) {
        if (c == '\n' && (lines.empty() || lines.back() != '\r')) lines += '\r';
        lines += c;
    }
    Bytes out = toUtf16(lines);
    out.insert(out.end(), {0, 0});
    return out;
}

std::string fromWindowsText(std::span<const std::uint8_t> data) {
    std::wstring text;
    text.reserve(data.size() / 2);
    for (std::size_t i = 0; i + 1 < data.size(); i += 2) {
        const auto unit = static_cast<wchar_t>(data[i] | data[i + 1] << 8);
        if (unit == 0) break;
        if (unit == L'\n' && !text.empty() && text.back() == L'\r') text.pop_back();
        text += unit;
    }
    return wideToUtf8(text);
}

}  // namespace solidvnc::rdp
