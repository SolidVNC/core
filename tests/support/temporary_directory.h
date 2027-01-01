// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <string>
#include <utility>

#include "solidvnc/base/disk_file.h"
#include "solidvnc/base/files.h"

#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif

namespace solidvnc::test {

/** A directory that goes away at the end of a test, with its files. */
struct TemporaryDirectory {
    std::string path;

    /**
     * Make an empty directory.
     * @param name  The name in the current directory.
     */
    explicit TemporaryDirectory(std::string name) : path(std::move(name)) {
        remove(path);
        makeDirectory(path);
    }
    ~TemporaryDirectory() { remove(path); }
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    /**
     * Get the path of a file in the directory.
     * @param name  The name.
     */
    std::string file(const std::string& name) const { return joinPath(path, name); }

private:
    /**
     * Delete a directory and its contents.
     * @param directory  The path.
     */
    static void remove(const std::string& directory) {
        for (const DiskEntry& entry : listDirectory(directory)) {
            const std::string item = joinPath(directory, entry.name);
            if (entry.type == DiskEntryType::Directory) remove(item);
            else removeFile(item);
        }
#ifdef _WIN32
        _rmdir(directory.c_str());
#else
        ::rmdir(directory.c_str());
#endif
    }
};

}  // namespace solidvnc::test
