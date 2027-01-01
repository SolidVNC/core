// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/text.h"

#include <cstdint>

namespace solidvnc {
namespace {

constexpr std::string_view kBase64Url = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

/**
 * Read one character of UTF-8 text.
 * @param text   The text.
 * @param index  The start of the character. The function moves it to the next one.
 * @return The code point, or U+FFFD if the sequence is not correct.
 */
char32_t nextCodePoint(std::string_view text, std::size_t& index) {
    constexpr char32_t kBad = 0xFFFD;
    const auto first = static_cast<std::uint8_t>(text[index++]);
    if (first < 0x80) return first;
    const int more = first >= 0xF0 ? 3 : first >= 0xE0 ? 2 : first >= 0xC2 ? 1 : 0;
    if (more == 0 || first > 0xF4) return kBad;
    char32_t value = first & (0x3F >> more);
    for (int i = 0; i < more; ++i) {
        if (index == text.size() || (static_cast<std::uint8_t>(text[index]) & 0xC0) != 0x80) {
            return kBad;
        }
        value = value << 6 | (static_cast<std::uint8_t>(text[index++]) & 0x3F);
    }
    return value;
}

}  // namespace

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string latin1ToUtf8(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char c : text) {
        const auto byte = static_cast<std::uint8_t>(c);
        if (byte < 0x80) {
            result += c;
        } else {
            result += static_cast<char>(0xC0 | byte >> 6);
            result += static_cast<char>(0x80 | (byte & 0x3F));
        }
    }
    return result;
}

std::string utf8ToLatin1(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const char32_t value = nextCodePoint(text, i);
        result += value < 0x100 ? static_cast<char>(value) : '?';
    }
    return result;
}

std::string toBase64Url(std::span<const std::uint8_t> data) {
    std::string text;
    unsigned bits = 0;
    int count = 0;
    for (const std::uint8_t byte : data) {
        bits = bits << 8 | byte;
        for (count += 8; count >= 6; count -= 6) text += kBase64Url[bits >> (count - 6) & 63];
    }
    if (count > 0) text += kBase64Url[bits << (6 - count) & 63];
    return text;
}

std::optional<std::vector<std::uint8_t>> fromBase64Url(std::string_view text) {
    std::vector<std::uint8_t> data;
    unsigned bits = 0;
    int count = 0;
    for (const char c : text) {
        const std::size_t value = kBase64Url.find(c);
        if (value == std::string_view::npos) return std::nullopt;
        bits = bits << 6 | static_cast<unsigned>(value);
        count += 6;
        if (count >= 8) {
            count -= 8;
            data.push_back(static_cast<std::uint8_t>(bits >> count));
        }
    }
    // The remaining bits must be zero, and one character has too few bits.
    if (count == 6 || (bits & ((1U << count) - 1)) != 0) return std::nullopt;
    return data;
}

void wipe(std::string& secret) noexcept {
    // The compiler cannot remove writes through a volatile pointer.
    volatile char* p = secret.data();
    for (std::size_t i = 0; i < secret.size(); ++i) p[i] = 0;
    secret.clear();
}

}  // namespace solidvnc
