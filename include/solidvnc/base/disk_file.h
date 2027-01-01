// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "solidvnc/base/files.h"

/** Functions for large files and for directories. All paths are UTF-8 text. */
namespace solidvnc {

/** The type of an entry in a directory. */
enum class DiskEntryType {
    None,  ///< There is no such entry.
    File,
    Directory,
    Other,  ///< A link, a device or a different type.
};

/** An entry in a directory. */
struct DiskEntry {
    std::string name;  ///< The name without the directory.
    DiskEntryType type = DiskEntryType::None;
    std::uint64_t size = 0;
    std::int64_t modified = 0;  ///< The last change, in seconds since 1970 (UTC).
};

/**
 * Get the properties of a path.
 * @param path        The path.
 * @param followLink  True to get the properties of the target of a link.
 */
DiskEntry diskEntry(const std::string& path, bool followLink);

/**
 * Get the contents of a directory, without "." and "..".
 * @param path  The path.
 * @return The entries in the sequence of their names. The list is empty after a failure.
 */
std::vector<DiskEntry> listDirectory(const std::string& path);

/**
 * Give a file a new name.
 * @param from  The path.
 * @param to    The new path, in the same directory.
 * @return False if there is an entry with the new name, or after a different failure.
 */
bool renameToNewFile(const std::string& from, const std::string& to);

/**
 * Set the time of the last change of a file. A failure has no effect.
 * @param path      The path.
 * @param modified  The time in seconds since 1970 (UTC).
 */
void setModified(const std::string& path, std::int64_t modified);

/** An open file. It can be larger than 4 GB, if the disk permits it. */
class DiskFile {
public:
    enum class Mode {
        Read,
        Append,  ///< Make the file if there is none. The program can read and write it, but no other program can write.
    };

    DiskFile() = default;
    ~DiskFile() { close(); }
    DiskFile(const DiskFile&) = delete;
    DiskFile& operator=(const DiskFile&) = delete;

    /**
     * Open a file.
     * @param path    The path. In the mode Append, it must not be a link.
     * @param mode    The mode.
     * @param access  The users who can read the file, if this function makes it.
     * @return False after a failure. failedForSpace() is then possibly true.
     */
    bool open(const std::string& path, Mode mode, FileAccess access = FileAccess::Default);

    /** Get the length of the file. */
    std::uint64_t size() const;

    /**
     * Change the length of the file, and go to its end.
     * @param length  The new length, not more than now.
     */
    bool truncate(std::uint64_t length);

    /**
     * Read from a position.
     * @param position  The first byte.
     * @param data      Receives the bytes.
     * @return The number of bytes. It is 0 at the end of the file, and nothing after a failure.
     */
    std::optional<std::size_t> read(std::uint64_t position, std::span<std::uint8_t> data);

    /**
     * Write at the end of the file.
     * @param data  The bytes.
     */
    bool append(std::span<const std::uint8_t> data);

    /**
     * Close the file.
     * @return False if the system could not write the last data.
     */
    bool close();

    /** Tell if the last failure occurred because the disk is full. */
    bool failedForSpace() const noexcept { return full_; }

private:
    /**
     * Go to a position.
     * @param position  The position.
     */
    bool seek(std::uint64_t position);

    static constexpr std::intptr_t kNone = -1;
    std::intptr_t handle_ = kNone;
    bool atEnd_ = false;  ///< The position is the end of the file.
    bool full_ = false;
};

}  // namespace solidvnc
