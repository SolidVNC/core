// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "solidvnc/files/file_desk.h"

namespace solidvnc {

/**
 * Reads and writes the files of the user of this program, in its own thread.
 *
 * A file that is not complete has a name that ends with ".part". A complete
 * file never replaces a different file: it gets a number in its name. The
 * class does not write through a link to a different directory.
 */
class LocalFiles final : public FileDesk {
public:
    /**
     * Keep the directory.
     * @param directory       The directory for the received files.
     * @param printDirectory  The directory for the received print jobs, for
     *                        example a temporary one. If it is empty, they go to
     *                        the first directory.
     */
    explicit LocalFiles(std::string directory, std::string printDirectory = {});

    /** Close all files and keep the parts. */
    ~LocalFiles() override;

    void start(FileDeskListener& listener) override;
    void receive(DeskNumber number, const FileInfo& info, const std::string& source) override;
    void write(DeskNumber number, FileBlock data) override;
    void finish(DeskNumber number) override;
    void open(DeskNumber number, const std::string& path) override;
    void read(DeskNumber number, std::uint64_t position, std::size_t count) override;
    void close(DeskNumber number, bool keepPart) override;

private:
    class Disk;
    std::unique_ptr<Disk> disk_;
};

/**
 * Get the files to send for a path. The function waits for the disk.
 * @param path  A file or a folder. The function ignores links in a folder.
 * @return The files. The list is empty if there is no such file, or if the folder is empty.
 */
std::vector<FileToSend> filesToSend(const std::string& path);

}  // namespace solidvnc
