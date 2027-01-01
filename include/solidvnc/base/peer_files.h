// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "solidvnc/base/printing.h"

namespace solidvnc {

/** The number of a file transfer. It is unique in a session, and 0 is not used. */
using FileId = std::uint32_t;

/** The properties of a file that one side offers. */
struct FileInfo {
    /**
     * The UTF-8 name. For a file in a folder, it has the folders and "/" between
     * them. For a print job, the receiver gets a usual name for the format.
     */
    std::string name;
    std::uint64_t size = 0;
    std::int64_t modified = 0;  ///< The last change, in seconds since 1970 (UTC).
    std::optional<PrintJob> print = {};  ///< The settings, if this file is a print job.
};

/** The cause of the end of a file transfer that is not complete. */
enum class FileStop : std::uint8_t {
    Cancelled = 0,    ///< A person stopped it.
    Refused = 1,      ///< The other side does not want the file, or does not permit it.
    NoAccess = 2,     ///< A computer cannot read or write the file.
    DiskFull = 3,     ///< The disk of the receiver has no space.
    Interrupted = 4,  ///< The sender can offer the same file again, and continue.
    Other = 5,
};

/**
 * The largest number of transfers in one direction at one time. Offers are also
 * transfers. Print jobs have their own count, thus they do not wait for files.
 */
inline constexpr int kMaxFileTransfers = 4;

/** The usual limit for PeerFiles::accept(). */
inline constexpr std::uint32_t kFileLimit = 1024 * 1024;

/**
 * Tell if a file name from a different computer is safe. Such a name always
 * stays in the directory of the receiver, on all systems.
 * @param name  The UTF-8 name, which can have folders with "/" between them.
 */
bool isSafeFileName(std::string_view name);

/**
 * Sends and receives files between two SolidVNC computers.
 *
 * This class does not use the disk. The program reads and writes the files in
 * its own thread or process, and it gets the events from PeerListener.
 *
 * - To send a file: offer(), wait for onFileAccepted(), send the data with
 *   send() while there is room(), and then call end().
 * - To receive a file: wait for onFileOffered(), call accept(), write the data
 *   of onFileData(), call confirm() for the data on the disk, and call saved()
 *   after onFileEnded().
 * - A print job is a file with FileInfo::print. Only the server can offer it.
 *
 * All threads can call the functions. They return false if the transfer does
 * not exist now, for example because the other side stopped it. On a client,
 * send() and end() can wait for the network.
 */
class PeerFiles {
public:
    virtual ~PeerFiles() = default;

    /**
     * Offer a file to the other side.
     * @param info  The properties. The name must be safe, but a print job does
     *              not use it.
     * @return The number of the transfer. 0 if the other side does not permit
     *         files now, if there are kMaxFileTransfers transfers, or if the
     *         client has no printer for the format of the print job.
     */
    virtual FileId offer(const FileInfo& info) = 0;

    /**
     * Get the number of bytes that send() accepts now.
     * @param id  The transfer.
     */
    virtual std::size_t room(FileId id) const = 0;

    /**
     * Send the next part of a file.
     * @param id    The transfer.
     * @param data  The bytes, not more than room().
     */
    virtual bool send(FileId id, std::span<const std::uint8_t> data) = 0;

    /**
     * Tell that all of the file was sent. onFileSaved() comes later.
     * @param id  The transfer.
     */
    virtual bool end(FileId id) = 0;

    /**
     * Accept a file from the other side.
     * @param id        The transfer.
     * @param position  The first byte to get. It is not 0 if this computer has
     *                  a part of the file from an earlier session.
     * @param limit     The largest number of bytes that confirm() did not get yet.
     */
    virtual bool accept(FileId id, std::uint64_t position = 0,
                        std::uint32_t limit = kFileLimit) = 0;

    /**
     * Tell that a part of a file is on the disk. The other side can then send
     * more. Without this call, the transfer has a pause.
     * @param id        The transfer.
     * @param position  The position in the file after that part.
     */
    virtual bool confirm(FileId id, std::uint64_t position) = 0;

    /**
     * Tell that a file is complete and has its name.
     * @param id  The transfer. onFileEnded() must come before this call.
     */
    virtual bool saved(FileId id) = 0;

    /**
     * Stop a transfer in one of the two directions, or refuse an offer.
     * @param id      The transfer.
     * @param reason  The cause, for the person at the other computer.
     */
    virtual bool stop(FileId id, FileStop reason) = 0;
};

}  // namespace solidvnc
