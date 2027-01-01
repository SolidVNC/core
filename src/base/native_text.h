// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The text for the file functions of Windows. CMakeLists.txt selects Unicode
// for the files that use this header, but not for Windows 95.
#pragma once

#include <windows.h>

#include <tchar.h>

#include <string>

#include "solidvnc/base/unicode.h"

namespace solidvnc {

using NativeString = std::basic_string<TCHAR>;

/**
 * Change UTF-8 text to the text type of this build. Windows 95 has no
 * Unicode file functions, thus its build uses the code page of the system.
 * @param text  The UTF-8 text.
 */
inline NativeString native(const std::string& text) {
    std::wstring wide = utf8ToWide(text);
#ifdef UNICODE
    return wide;
#else
    std::string out(wide.size() * 2 + 1, '\0');
    const int length = WideCharToMultiByte(CP_ACP, 0, wide.data(), static_cast<int>(wide.size()),
                                           out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    out.resize(static_cast<std::size_t>(length));
    return out;
#endif
}

/**
 * Change text of the system to UTF-8.
 * @param text  The text.
 */
inline std::string fromNative(const TCHAR* text) {
#ifdef UNICODE
    return wideToUtf8(text);
#else
    std::wstring wide(std::char_traits<char>::length(text), L'\0');
    const int length = MultiByteToWideChar(CP_ACP, 0, text, static_cast<int>(wide.size()),
                                           wide.data(), static_cast<int>(wide.size()));
    wide.resize(static_cast<std::size_t>(length));
    return wideToUtf8(wide);
#endif
}

}  // namespace solidvnc
