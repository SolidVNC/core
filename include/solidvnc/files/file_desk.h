// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "solidvnc/base/peer_files.h"

namespace solidvnc {

/** A part of a file. Two lists can have the same part without a copy. */
using FileBlock = std::shared_ptr<const std::vector<std::uint8_t>>;

/** A file that the user selected, or that is in a folder that the user selected. */
struct FileToSend {
    std::string path;  ///< The full path.
    std::string name;  ///< The name for the other computer, with the folders from the selected folder.
    std::optional<PrintJob> print = {};  ///< The settings of a print job. The name is then not necessary.
};

/** The number of an open file at a FileDesk. The user of the desk selects it, and uses it only one time. */
using DeskNumber = std::uint32_t;

/**
 * Receives the results of a FileDesk. All threads can call the functions, and
 * they do not wait. They ignore a number that is not in use now.
 */
class FileDeskListener {
public:
    virtual ~FileDeskListener() = default;

    /**
     * The desk started, or a different person uses it. All numbers are then
     * closed, and the desk kept the parts of the files.
     * @param owner  The name of the person who owns the files. It is empty while
     *               there is no such person. The desk then does no work.
     */
    virtual void onDeskChanged(const std::string& owner) = 0;

    /**
     * More of a received file is on the disk.
     * @param number    The file.
     * @param position  The length of the part on the disk. The first call comes
     *                  after FileDesk::receive(), with the length of the part from
     *                  an earlier connection, or 0.
     */
    virtual void onWritten(DeskNumber number, std::uint64_t position) = 0;

    /**
     * A received file is complete. Its number is closed.
     * @param number  The file.
     * @param path    The full path of the file.
     */
    virtual void onSaved(DeskNumber number, const std::string& path) = 0;

    /**
     * A file is ready for FileDesk::read().
     * @param number  The file.
     * @param info    The properties. The name has no folders.
     */
    virtual void onOpened(DeskNumber number, const FileInfo& info) = 0;

    /**
     * The result of FileDesk::read().
     * @param number  The file.
     * @param data    The bytes. It is empty at the end of the file.
     */
    virtual void onRead(DeskNumber number, FileBlock data) = 0;

    /**
     * The desk cannot continue with a file. Its number is closed.
     * @param number  The file.
     * @param reason  The cause.
     */
    virtual void onFailed(DeskNumber number, FileStop reason) = 0;
};

/**
 * Reads and writes the files for FileExchange.
 *
 * LocalFiles uses the disk in its own thread. A different class can give the
 * work to a program of a different user. No function waits for the disk. The
 * results come to the FileDeskListener, for each file in the sequence of the
 * calls.
 */
class FileDesk {
public:
    virtual ~FileDesk() = default;

    /**
     * Start the work. onDeskChanged() tells when the desk is ready.
     * @param listener  Receives the results. It must exist longer than the desk.
     */
    virtual void start(FileDeskListener& listener) = 0;

    /**
     * Make a file for data from a different computer, or continue with its
     * part from an earlier connection. onWritten() tells the length of the part.
     * @param number  A new number.
     * @param info    The properties. The name can have folders. FileInfo::print
     *                tells if the file is a print job.
     * @param source  The person or the computer that sends the file. A file never
     *                continues with a part from a different source.
     */
    virtual void receive(DeskNumber number, const FileInfo& info, const std::string& source) = 0;

    /**
     * Write the next part of a file. onWritten() comes after it.
     * @param number  The file.
     * @param data    The bytes.
     */
    virtual void write(DeskNumber number, FileBlock data) = 0;

    /**
     * Give a complete file its name. onSaved() comes after it.
     * @param number  The file.
     */
    virtual void finish(DeskNumber number) = 0;

    /**
     * Open a file of this computer. onOpened() comes after it.
     * @param number  A new number.
     * @param path    The full path.
     */
    virtual void open(DeskNumber number, const std::string& path) = 0;

    /**
     * Read a part of an open file. onRead() comes after it.
     * @param number    The file.
     * @param position  The first byte.
     * @param count     The largest number of bytes.
     */
    virtual void read(DeskNumber number, std::uint64_t position, std::size_t count) = 0;

    /**
     * Close a file.
     * @param number    The file.
     * @param keepPart  True to keep the part of a received file, to continue later.
     */
    virtual void close(DeskNumber number, bool keepPart) = 0;
};

}  // namespace solidvnc
