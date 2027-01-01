// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <span>
#include <vector>

#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/feature.h"
#include "solidvnc/base/peer_files.h"
#include "solidvnc/base/peer_listener.h"

namespace solidvnc::rfb {

/** The two sides of the channel between two SolidVNC computers. */
enum class PeerSide { Client, Server };

/** Sends the messages of a FileTable. */
class FileOutput {
public:
    virtual ~FileOutput() = default;

    /** Get the features that the two sides permit now. */
    virtual Feature features() const noexcept = 0;

    /**
     * Tell if the printer of the client can print a format.
     * @param format  The format.
     */
    virtual bool canPrint(PrintFormat format) const = 0;

    /**
     * Send a message about a file soon.
     * @param message  The message.
     */
    virtual void sendFileMessage(const ByteWriter& message) = 0;

    /**
     * Send a part of a file after the messages that are more important.
     * @param id       The transfer.
     * @param message  The message.
     */
    virtual void sendFilePart(FileId id, const ByteWriter& message) = 0;

    /**
     * Remove the parts of a file that the session did not send yet.
     * @param id  The transfer.
     */
    virtual void removeFileParts(FileId id) = 0;

    /** Start to send. The table calls this function without its lock. */
    virtual void sendNow() = 0;
};

/**
 * The file transfers of one side, in the two directions.
 *
 * The object keeps the position of each transfer, and refuses data that is
 * more than the limit. read() and close() are for the thread of the session.
 * All threads can call the other functions.
 */
class FileTable final : public PeerFiles {
public:
    /**
     * Make an empty table.
     * @param side      This side.
     * @param output    Sends the messages. It must exist longer than the table.
     * @param listener  Receives the events. It must exist longer than the table.
     */
    FileTable(PeerSide side, FileOutput& output, PeerListener& listener)
        : side_(side), output_(output), listener_(listener),
          nextId_(side == PeerSide::Client ? 1 : 2) {}

    FileId offer(const FileInfo& info) override;
    std::size_t room(FileId id) const override;
    bool send(FileId id, std::span<const std::uint8_t> data) override;
    bool end(FileId id) override;
    bool accept(FileId id, std::uint64_t position, std::uint32_t limit) override;
    bool confirm(FileId id, std::uint64_t position) override;
    bool saved(FileId id) override;
    bool stop(FileId id, FileStop reason) override;

    /**
     * Use a message of the other side.
     * @param type  The type of the message.
     * @param data  The data after the type.
     */
    void read(std::uint8_t type, std::span<const std::uint8_t> data);

    /**
     * End the transfers in the directions that are not permitted now.
     * @return The transfers that ended.
     */
    std::vector<FileId> close();

    /**
     * Remove all transfers without a message, because the connection ends. The
     * other side must not think that a person refused the files.
     */
    void clear();

private:
    enum class Step { Offered, Active, Ended };

    /** One transfer. */
    struct Transfer {
        std::uint64_t size = 0;
        std::uint64_t position = 0;   ///< The bytes that the sender sent, or the receiver got.
        std::uint64_t confirmed = 0;  ///< The bytes that are on the disk of the receiver.
        std::uint32_t limit = 0;      ///< The largest difference of the two values.
        Step step = Step::Offered;
        bool print = false;  ///< This is a print job.

        /**
         * Start after the offer.
         * @param start   The first byte to send.
         * @param window  The limit.
         */
        void activate(std::uint64_t start, std::uint32_t window) {
            position = confirmed = start;
            limit = window;
            step = Step::Active;
        }
    };
    using Transfers = std::map<FileId, Transfer>;

    /**
     * Change the table with the lock, and then send the messages.
     * @param action  The change. Its result is 0 or false if it did nothing.
     * @return The result of the action.
     */
    template <class Action>
    auto change(Action action);

    /**
     * Remove a transfer and tell the other side. The caller has the lock.
     * @param id      The transfer.
     * @param reason  The cause.
     */
    bool remove(FileId id, FileStop reason);

    /**
     * Tell if this side sends the file.
     * @param id  The transfer. The client has odd numbers, and the server has even ones.
     */
    bool isOutgoing(FileId id) const { return (id % 2 != 0) == (side_ == PeerSide::Client); }

    /**
     * Tell if the two sides permit files or print jobs in a direction.
     * @param outgoing  True for the files that this side sends.
     * @param print     True for print jobs.
     */
    bool permits(bool outgoing, bool print) const;

    /**
     * Tell if there is a place for one more transfer. The caller has the lock.
     * @param outgoing  True for the files that this side sends.
     * @param print     True for print jobs.
     */
    bool hasPlace(bool outgoing, bool print) const;

    /**
     * Find a transfer in a step. The caller has the lock.
     * @param id        The transfer.
     * @param outgoing  True if this side must be the sender.
     * @param step      The step.
     * @return The transfer, or null.
     */
    Transfer* find(FileId id, bool outgoing, Step step);

    /**
     * Get the number of bytes that the sender can send. The caller has the lock.
     * @param transfer  The transfer.
     */
    static std::uint64_t roomOf(const Transfer& transfer);

    // Each function uses one type of message. `data` is the part after the number.
    void readOffer(FileId id, std::span<const std::uint8_t> data);
    void readPrintOffer(FileId id, std::span<const std::uint8_t> data);
    void readAccept(FileId id, std::span<const std::uint8_t> data);
    void readData(FileId id, std::span<const std::uint8_t> data);
    void readReceived(FileId id, std::span<const std::uint8_t> data);
    void readEnd(FileId id);
    void readSaved(FileId id);
    void readStop(FileId id, std::span<const std::uint8_t> data);

    /**
     * Add an offer of the other side, and tell the program.
     * @param id      The transfer.
     * @param info    The properties.
     * @param wanted  False to refuse the offer.
     */
    void addOffer(FileId id, const FileInfo& info, bool wanted);

    const PeerSide side_;
    FileOutput& output_;
    PeerListener& listener_;
    mutable std::mutex mutex_;  ///< Protects the values below.
    Transfers transfers_;
    FileId nextId_;
};

}  // namespace solidvnc::rfb
