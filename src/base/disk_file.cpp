// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/disk_file.h"

#include <algorithm>
#include <cstdio>
#include <utility>

#ifdef _WIN32
#include "native_text.h"
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifndef __MSDOS__
#include <sys/file.h>
#endif
#include <unistd.h>
#include <utime.h>

#include <cerrno>
#endif

#include "solidvnc/base/files.h"

namespace solidvnc {

#ifdef _WIN32
namespace {

/** The time from 1601, the start of the Windows time, to 1970. */
constexpr std::int64_t kSecondsTo1970 = 11644473600;
constexpr std::int64_t kTicksPerSecond = 10000000;

/**
 * Join the two halves of a 64-bit value.
 * @param high  The upper half.
 * @param low   The lower half.
 */
constexpr std::uint64_t joinHalves(DWORD high, DWORD low) { return std::uint64_t{high} << 32 | low; }

/**
 * Change the data of Windows to a directory entry.
 * @param data  The data.
 */
DiskEntry makeEntry(const WIN32_FIND_DATA& data) {
    DiskEntry entry;
    entry.name = fromNative(data.cFileName);
    const DWORD attributes = data.dwFileAttributes;
    // A junction is a link to a different directory.
    if ((attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) != 0) entry.type = DiskEntryType::Other;
    else if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) entry.type = DiskEntryType::Directory;
    else entry.type = DiskEntryType::File;
    entry.size = joinHalves(data.nFileSizeHigh, data.nFileSizeLow);
    const auto ticks =
        static_cast<std::int64_t>(joinHalves(data.ftLastWriteTime.dwHighDateTime, data.ftLastWriteTime.dwLowDateTime));
    entry.modified = ticks / kTicksPerSecond - kSecondsTo1970;
    return entry;
}

/** Get the file handle. */
HANDLE toHandle(std::intptr_t handle) { return reinterpret_cast<HANDLE>(handle); }

/** Tell if the last function failed because the disk is full. */
bool diskIsFull() {
    const DWORD error = GetLastError();
    return error == ERROR_DISK_FULL || error == ERROR_HANDLE_DISK_FULL;
}

}  // namespace

DiskEntry diskEntry(const std::string& path, bool followLink) {
    DiskEntry entry;
    // FindFirstFile() accepts a pattern, and not the root of a disk.
    const DWORD attributes =
        path.find_first_of("*?") == std::string::npos ? GetFileAttributes(native(path).c_str()) : 0xFFFFFFFF;
    if (attributes == 0xFFFFFFFF) return entry;
    WIN32_FIND_DATA data;
    const HANDLE search = FindFirstFile(native(path).c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) {
        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) entry.type = DiskEntryType::Directory;
        return entry;
    }
    FindClose(search);
    if (followLink) data.dwFileAttributes &= ~static_cast<DWORD>(FILE_ATTRIBUTE_REPARSE_POINT);
    return makeEntry(data);
}

std::vector<DiskEntry> listDirectory(const std::string& path) {
    std::vector<DiskEntry> entries;
    WIN32_FIND_DATA data;
    const HANDLE search = FindFirstFile(native(joinPath(path, "*")).c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) return entries;
    do {
        DiskEntry entry = makeEntry(data);
        if (entry.name != "." && entry.name != "..") entries.push_back(std::move(entry));
    } while (FindNextFile(search, &data));
    FindClose(search);
    std::ranges::sort(entries, {}, &DiskEntry::name);
    return entries;
}

bool renameToNewFile(const std::string& from, const std::string& to) {
    return MoveFile(native(from).c_str(), native(to).c_str()) != 0;
}

void setModified(const std::string& path, std::int64_t modified) {
    if (modified <= -kSecondsTo1970 || modified > INT64_MAX / kTicksPerSecond - kSecondsTo1970) return;
    const auto ticks = static_cast<std::uint64_t>((modified + kSecondsTo1970) * kTicksPerSecond);
    const FILETIME time{static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
    const HANDLE file = CreateFile(native(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0,
                                   nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    SetFileTime(file, nullptr, nullptr, &time);
    CloseHandle(file);
}

bool DiskFile::open(const std::string& path, Mode mode, FileAccess) {
    close();
    const bool append = mode == Mode::Append;
    if (append && diskEntry(path, false).type == DiskEntryType::Other) return false;
    const HANDLE file =
        CreateFile(native(path).c_str(), append ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ,
                   append ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                   append ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    full_ = file == INVALID_HANDLE_VALUE && diskIsFull();
    if (file == INVALID_HANDLE_VALUE) return false;
    handle_ = reinterpret_cast<std::intptr_t>(file);
    atEnd_ = false;
    return true;
}

std::uint64_t DiskFile::size() const {
    DWORD high = 0;
    const DWORD low = GetFileSize(toHandle(handle_), &high);
    return low == INVALID_FILE_SIZE && GetLastError() != NO_ERROR ? 0 : joinHalves(high, low);
}

bool DiskFile::seek(std::uint64_t position) {
    LONG high = static_cast<LONG>(position >> 32);
    SetLastError(NO_ERROR);
    return SetFilePointer(toHandle(handle_), static_cast<LONG>(position), &high, FILE_BEGIN) !=
               INVALID_SET_FILE_POINTER ||
           GetLastError() == NO_ERROR;
}

bool DiskFile::truncate(std::uint64_t length) {
    atEnd_ = seek(length) && SetEndOfFile(toHandle(handle_));
    return atEnd_;
}

std::optional<std::size_t> DiskFile::read(std::uint64_t position, std::span<std::uint8_t> data) {
    DWORD count = 0;
    atEnd_ = false;
    if (!seek(position) ||
        !ReadFile(toHandle(handle_), data.data(), static_cast<DWORD>(data.size()), &count, nullptr)) {
        return std::nullopt;
    }
    return count;
}

bool DiskFile::append(std::span<const std::uint8_t> data) {
    DWORD count = 0;
    if (!atEnd_ && !seek(size())) return false;
    atEnd_ = true;
    const bool good = WriteFile(toHandle(handle_), data.data(), static_cast<DWORD>(data.size()), &count, nullptr) != 0;
    // Windows 95 tells of a full disk only with the smaller number.
    full_ = good ? count != data.size() : diskIsFull();
    return good && count == data.size();
}

bool DiskFile::close() {
    if (handle_ == kNone) return true;
    const bool good = CloseHandle(toHandle(handle_)) != 0;
    handle_ = kNone;
    return good;
}

#else
namespace {

#ifdef __MSDOS__
constexpr const char* kSeparators = "/\\:";
#else
constexpr const char* kSeparators = "/";
#endif

/**
 * Change the data of the system to a directory entry.
 * @param name  The name without the directory.
 * @param data  The data.
 */
DiskEntry makeEntry(std::string name, const struct stat& data) {
    DiskEntry entry;
    entry.name = std::move(name);
    if (S_ISREG(data.st_mode)) entry.type = DiskEntryType::File;
    else if (S_ISDIR(data.st_mode)) entry.type = DiskEntryType::Directory;
    else entry.type = DiskEntryType::Other;
    entry.size = static_cast<std::uint64_t>(data.st_size);
    entry.modified = data.st_mtime;
    return entry;
}

/** Tell if the last function failed because the disk is full. */
bool diskIsFull() {
#ifdef EDQUOT
    if (errno == EDQUOT) return true;
#endif
    return errno == ENOSPC;
}

}  // namespace

DiskEntry diskEntry(const std::string& path, bool followLink) {
    struct stat data{};
#ifdef __MSDOS__
    static_cast<void>(followLink);  // DOS has no links.
    const int result = ::stat(path.c_str(), &data);
#else
    const int result = followLink ? ::stat(path.c_str(), &data) : ::lstat(path.c_str(), &data);
#endif
    return result == 0 ? makeEntry(path.substr(path.find_last_of(kSeparators) + 1), data) : DiskEntry{};
}

std::vector<DiskEntry> listDirectory(const std::string& path) {
    std::vector<DiskEntry> entries;
    DIR* const directory = ::opendir(path.c_str());
    if (directory == nullptr) return entries;
    while (const dirent* const item = ::readdir(directory)) {
        const std::string name = item->d_name;
        if (name == "." || name == "..") continue;
        DiskEntry entry = diskEntry(joinPath(path, name), false);
        if (entry.type != DiskEntryType::None) entries.push_back(std::move(entry));
    }
    ::closedir(directory);
    std::ranges::sort(entries, {}, &DiskEntry::name);
    return entries;
}

bool renameToNewFile(const std::string& from, const std::string& to) {
#ifndef __MSDOS__
    // rename() replaces a file, but link() does not.
    if (::link(from.c_str(), to.c_str()) == 0) return ::unlink(from.c_str()) == 0;
    if (errno == EEXIST) return false;
    // Some disks have no links, for example a USB disk.
#endif
    return diskEntry(to, false).type == DiskEntryType::None && std::rename(from.c_str(), to.c_str()) == 0;
}

void setModified(const std::string& path, std::int64_t modified) {
    const auto time = static_cast<time_t>(modified);
    if (time != modified) return;
    const utimbuf times{time, time};
    ::utime(path.c_str(), &times);
}

bool DiskFile::open(const std::string& path, Mode mode, FileAccess access) {
    close();
    int flags = mode == Mode::Append ? O_RDWR | O_CREAT : O_RDONLY;
#ifdef O_NOFOLLOW
    if (mode == Mode::Append) flags |= O_NOFOLLOW;
#endif
#ifdef O_NONBLOCK
    flags |= O_NONBLOCK;  // A pipe with the name of a file must not stop the program.
#endif
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
#ifdef O_BINARY
    flags |= O_BINARY;
#endif
    const int file = ::open(path.c_str(), flags, access == FileAccess::Owner ? 0600 : 0666);
    full_ = file < 0 && diskIsFull();
    if (file < 0) return false;
    handle_ = file;
    atEnd_ = false;
    struct stat data{};
    if (::fstat(file, &data) != 0 || !S_ISREG(data.st_mode)) {
        close();
        return false;
    }
#ifndef __MSDOS__
    // Some disks have no locks. This is not a failure.
    if (mode == Mode::Append && ::flock(file, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK) {
        close();
        return false;
    }
#endif
    return true;
}

std::uint64_t DiskFile::size() const {
    struct stat data{};
    return ::fstat(static_cast<int>(handle_), &data) == 0 ? static_cast<std::uint64_t>(data.st_size) : 0;
}

bool DiskFile::seek(std::uint64_t position) {
    const auto target = static_cast<off_t>(position);
    return ::lseek(static_cast<int>(handle_), target, SEEK_SET) == target;
}

bool DiskFile::truncate(std::uint64_t length) {
    atEnd_ = ::ftruncate(static_cast<int>(handle_), static_cast<off_t>(length)) == 0 && seek(length);
    return atEnd_;
}

std::optional<std::size_t> DiskFile::read(std::uint64_t position, std::span<std::uint8_t> data) {
    atEnd_ = false;
    if (!seek(position)) return std::nullopt;
    const auto count = ::read(static_cast<int>(handle_), data.data(), data.size());
    if (count < 0) return std::nullopt;
    return static_cast<std::size_t>(count);
}

bool DiskFile::append(std::span<const std::uint8_t> data) {
    if (!atEnd_ && !seek(size())) return false;
    atEnd_ = true;
    full_ = false;
    while (!data.empty()) {
        const auto count = ::write(static_cast<int>(handle_), data.data(), data.size());
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            full_ = count == 0 || diskIsFull();  // DOS writes 0 bytes on a full disk.
            return false;
        }
        data = data.subspan(static_cast<std::size_t>(count));
    }
    return true;
}

bool DiskFile::close() {
    if (handle_ == kNone) return true;
    const int result = ::close(static_cast<int>(handle_));
    handle_ = kNone;
    return result == 0;
}
#endif

}  // namespace solidvnc
