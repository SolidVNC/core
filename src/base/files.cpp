// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/files.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>

#ifdef _WIN32
#include "native_text.h"
#endif

#ifdef _WIN32
#include <direct.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifdef __MSDOS__
#include <dos.h>
#endif
#include "system.h"
#ifdef SOLIDVNC_CLASSIC_MAC
#include "classic_mac.h"
#endif

namespace solidvnc {
namespace {

#ifdef _WIN32
constexpr char kSeparator = '\\';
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

/**
 * Get a directory of the user from the registry.
 * @param name  The name of the value.
 * @return The path, or an empty text.
 */
std::string shellDirectory(const char* name) {
    HKEY key = nullptr;
    const TCHAR* const path = TEXT("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders");
    if (RegOpenKeyEx(HKEY_CURRENT_USER, path, 0, KEY_READ, &key) != ERROR_SUCCESS) return {};
    TCHAR value[MAX_PATH + 1] = {};  // The last character is always 0.
    DWORD size = MAX_PATH * sizeof(TCHAR);
    DWORD type = 0;
    const LONG result =
        RegQueryValueEx(key, native(name).c_str(), nullptr, &type, reinterpret_cast<BYTE*>(value), &size);
    RegCloseKey(key);
    return result == ERROR_SUCCESS && type == REG_SZ ? fromNative(value) : std::string();
}

/** Get the directory of the user for downloads. */
std::string userDownloads() {
    // Windows Vista and later have the first one. The name is that of the public KNOWNFOLDERID.
    for (const char* const name : {"{374DE290-123F-4565-9164-39C4925E467B}", "Personal"}) {
        const std::string directory = shellDirectory(name);
        if (!directory.empty()) return directory;
    }
    return joinPath(systemSettings(), "Downloads");
}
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
#if defined(SOLIDVNC_CLASSIC_MAC)
    return mac::preferencesFolder();
#elif defined(__APPLE__)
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

/** Get the directory of the user for downloads. */
std::string userDownloads() {
#if defined(__MSDOS__)
    return joinPath(systemSettings(), "DOWNLOAD");
#elif defined(SOLIDVNC_CLASSIC_MAC)
    return joinPath(mac::desktopFolder(), "SolidVNC Downloads");
#else
    const std::string home = environment("HOME");
#if !defined(__APPLE__)
    // The desktop keeps the path in a line: XDG_DOWNLOAD_DIR="$HOME/Downloads"
    const std::string config = readFile(joinPath(systemSettings(), "user-dirs.dirs")).value_or("");
    constexpr std::string_view kStart = "\nXDG_DOWNLOAD_DIR=\"";
    const std::size_t start = ("\n" + config).find(kStart);
    if (start != std::string::npos) {
        const std::size_t first = start + kStart.size() - 1;
        const std::string path = config.substr(first, config.find('"', first) - first);
        constexpr std::string_view kHome = "$HOME";
        if (path.starts_with('/')) return path;
        // A path that is equal to the home directory switches the directory off.
        if (path.starts_with(kHome) && path.size() > kHome.size() + 1) return home + path.substr(kHome.size());
    }
#endif
    return joinPath(home, "Downloads");
#endif
}

#if defined(__APPLE__) || defined(SOLIDVNC_CLASSIC_MAC)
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
#ifdef SOLIDVNC_CLASSIC_MAC
    // A name has a maximum of 31 characters.
    const std::size_t name = path.rfind('/') + 1;
    return path.substr(0, name) + path.substr(name, 27) + ".new";
#else
    return path + ".new";
#endif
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

std::string downloadsDirectory() {
    const std::string directory = userDownloads();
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
