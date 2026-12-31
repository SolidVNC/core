// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/unicode.h"

#include <cstdint>

namespace solidvnc {
namespace {

constexpr char32_t kReplacement = 0xFFFD;

/**
 * Add one character to UTF-8 text.
 * @param out   The text.
 * @param code  The character.
 */
void appendUtf8(std::string& out, char32_t code) {
    const auto put = [&out](char32_t byte) { out.push_back(static_cast<char>(byte)); };
    if (code < 0x80) {
        put(code);
        return;
    }
    if (code < 0x800) {
        put(0xC0 | (code >> 6));
    } else {
        if (code < 0x10000) {
            put(0xE0 | (code >> 12));
        } else {
            put(0xF0 | (code >> 18));
            put(0x80 | ((code >> 12) & 0x3F));
        }
        put(0x80 | ((code >> 6) & 0x3F));
    }
    put(0x80 | (code & 0x3F));
}

/**
 * Read one character from UTF-8 text.
 * @param text      The text.
 * @param position  The start of the character. The function moves it to the next one.
 */
char32_t nextCharacter(std::string_view text, std::size_t& position) {
    const auto byte = [&](std::size_t i) { return static_cast<std::uint8_t>(text[i]); };
    const std::uint8_t first = byte(position++);
    if (first < 0x80) return first;
    const int more = first >= 0xF0 ? 3 : first >= 0xE0 ? 2 : 1;
    if (first < 0xC2 || first > 0xF4) return kReplacement;
    char32_t code = first & (0x3F >> more);
    for (int i = 0; i < more; ++i) {
        if (position == text.size() || (byte(position) & 0xC0) != 0x80) return kReplacement;
        code = (code << 6) | (byte(position++) & 0x3F);
    }
    // A character must have its shortest form.
    constexpr char32_t kSmallest[] = {0x80, 0x800, 0x10000};
    const bool surrogate = isHighSurrogate(code) || isLowSurrogate(code);
    return code < kSmallest[more - 1] || surrogate || code > 0x10FFFF ? kReplacement : code;
}

}  // namespace

std::string wideToUtf8(std::wstring_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        char32_t code = static_cast<char32_t>(text[i]);
        if (isHighSurrogate(code) && i + 1 < text.size() &&
            isLowSurrogate(static_cast<char32_t>(text[i + 1]))) {
            code = joinSurrogates(code, static_cast<char32_t>(text[++i]));
        } else if (isHighSurrogate(code) || isLowSurrogate(code) || code > 0x10FFFF) {
            code = kReplacement;
        }
        appendUtf8(out, code);
    }
    return out;
}

std::wstring utf8ToWide(std::string_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const char32_t code = nextCharacter(text, i);
        if constexpr (sizeof(wchar_t) == 2) {
            if (code >= 0x10000) {
                out.push_back(static_cast<wchar_t>(0xD800 + ((code - 0x10000) >> 10)));
                out.push_back(static_cast<wchar_t>(0xDC00 + (code & 0x3FF)));
                continue;
            }
        }
        out.push_back(static_cast<wchar_t>(code));
    }
    return out;
}

}  // namespace solidvnc
