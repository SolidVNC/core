// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/files.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>

#include "solidvnc/base/unicode.h"

#ifdef _WIN32
#include <windows.h>

#include <direct.h>
#include <tchar.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifdef __MSDOS__
#include <dos.h>
#endif

namespace solidvnc {
namespace {

#ifdef _WIN32
constexpr char kSeparator = '\\';
using NativeString = std::basic_string<TCHAR>;

/**
 * Change UTF-8 text to the text type of this build. Windows 95 has no
 * Unicode file functions, thus its build uses the code page of the system.
 * @param text  The UTF-8 text.
 */
NativeString native(const std::string& text) {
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
std::string fromNative(const TCHAR* text) {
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

/** Open a file. The parameters are those of fopen(). */
std::FILE* openFile(const std::string& path, const char* mode) {
    return _tfopen(native(path).c_str(), native(mode).c_str());
}

/**
 * Open a new file for contents. A file has the access of its directory.
 * @param path  The UTF-8 path.
 */
std::FILE* createFile(const std::string& path, FileAccess) { return openFile(path, "wb"); }

/**
 * Give a file a new name. The function replaces the target.
 * @param from  The old name.
 * @param to    The new name.
 * @return False if the function failed.
 */
bool replaceFile(const std::string& from, const std::string& to) {
    const NativeString source = native(from);
    const NativeString target = native(to);
    if (MoveFileEx(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    // Windows 95 has no MoveFileEx().
    if (GetLastError() != ERROR_CALL_NOT_IMPLEMENTED) return false;
    DeleteFile(target.c_str());
    return MoveFile(source.c_str(), target.c_str()) != 0;
}

/** Get the directory of the system for the settings of all programs. */
std::string systemSettings() {
    // Windows 95 has no directory for the settings of a user.
    const std::string directory = environment("APPDATA");
    return directory.empty() ? environment("windir") : directory;
}
constexpr std::string_view kDirectoryName = "SolidVNC";
#else
#ifdef __MSDOS__
constexpr char kSeparator = '\\';
#else
constexpr char kSeparator = '/';
#endif

/** Open a file. The parameters are those of fopen(). */
std::FILE* openFile(const std::string& path, const char* mode) {
    return std::fopen(path.c_str(), mode);
}

/**
 * Open a new file for contents.
 * @param path    The path. No file must have this name.
 * @param access  The users who can read the file.
 */
std::FILE* createFile(const std::string& path, FileAccess access) {
    const mode_t mode = access == FileAccess::Owner ? 0600 : 0666;
    int flags = O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC;
#ifdef O_BINARY
    flags |= O_BINARY;  // DOS changes the ends of the lines without this flag.
#endif
    const int number = ::open(path.c_str(), flags, mode);
    return number < 0 ? nullptr : ::fdopen(number, "wb");
}

/**
 * Give a file a new name. The function replaces the target.
 * @param from  The old name.
 * @param to    The new name.
 * @return False if the function failed.
 */
bool replaceFile(const std::string& from, const std::string& to) {
    return std::rename(from.c_str(), to.c_str()) == 0;
}

/** Get the directory of the system for the settings of all programs. */
std::string systemSettings() {
#if defined(__APPLE__)
    return environment("HOME") + "/Library/Application Support";
#elif defined(__MSDOS__)
    // DOS has no users, thus a program keeps its settings in its own directory.
    const std::string program = __argv[0];
    const std::size_t end = program.find_last_of("\\/:");
    return end == std::string::npos ? "." : program.substr(0, end + 1);
#else
    const std::string directory = environment("XDG_CONFIG_HOME");
    return directory.empty() ? environment("HOME") + "/.config" : directory;
#endif
}
#if defined(__APPLE__)
constexpr std::string_view kDirectoryName = "SolidVNC";
#elif defined(__MSDOS__)
constexpr std::string_view kDirectoryName = "SETTINGS";
#else
constexpr std::string_view kDirectoryName = "solidvnc";
#endif
#endif

/**
 * Get the name of the new file that replaces a file after a good write.
 * @param path  The path of the file to replace.
 */
std::string temporaryPath(const std::string& path) {
#ifdef __MSDOS__
    // A DOS name has only one extension. DOS ignores a second one, and then
    // the two names would be the same file.
    const std::size_t dot = path.find_last_of("./\\:");
    if (dot != std::string::npos && path[dot] == '.') return path.substr(0, dot) + ".new";
#endif
    return path + ".new";
}

/** Closes a file. */
struct FileCloser {
    void operator()(std::FILE* file) const { std::fclose(file); }
};
using File = std::unique_ptr<std::FILE, FileCloser>;

}  // namespace

void removeFile(const std::string& path) {
#ifdef _WIN32
    _tremove(native(path).c_str());
#else
    std::remove(path.c_str());
#endif
}

void makeDirectory(const std::string& path) {
#ifdef _WIN32
    CreateDirectory(native(path).c_str(), nullptr);
#else
    ::mkdir(path.c_str(), 0700);
#endif
}

std::optional<std::string> readFile(const std::string& path) {
    const File file(openFile(path, "rb"));
    if (!file) return std::nullopt;
    std::string contents;
    char block[4096];
    while (const std::size_t count = std::fread(block, 1, sizeof block, file.get())) {
        contents.append(block, count);
    }
    if (std::ferror(file.get()) != 0) return std::nullopt;
    return contents;
}

void writeFile(const std::string& path, std::string_view contents, FileAccess access) {
    const std::string temporary = temporaryPath(path);
    // An old file can stay after a power failure. Its access can be wrong.
    removeFile(temporary);
    File file(createFile(temporary, access));
    bool good = file && std::fwrite(contents.data(), 1, contents.size(), file.get()) == contents.size();
    // fclose() writes the last data, thus its result is important.
    if (file) good = std::fclose(file.release()) == 0 && good;
    if (good && replaceFile(temporary, path)) return;
    removeFile(temporary);
    throw std::runtime_error("Cannot write the file " + path + ".");
}

std::string settingsDirectory() {
    std::string directory = environment("SOLIDVNC_CONFIG_DIR");
    if (directory.empty()) {
        const std::string parent = systemSettings();
        makeDirectory(parent);
        directory = joinPath(parent, kDirectoryName);
    }
    makeDirectory(directory);
    return directory;
}

std::string joinPath(const std::string& directory, std::string_view name) {
    std::string path = directory;
    if (!path.empty() && path.back() != kSeparator) path.push_back(kSeparator);
    return path.append(name);
}

std::string environment(const char* name) {
#ifdef _WIN32
    const TCHAR* value = _tgetenv(native(name).c_str());
    return value == nullptr ? std::string() : fromNative(value);
#else
    const char* value = std::getenv(name);
    return value == nullptr ? std::string() : value;
#endif
}

}  // namespace solidvnc
