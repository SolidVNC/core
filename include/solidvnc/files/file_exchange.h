// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "solidvnc/base/peer_listener.h"
#include "solidvnc/files/file_desk.h"

namespace solidvnc {

/** The number of a transfer in the list of a FileExchange. */
using TransferNumber = std::uint32_t;

/** The number of a connection at a FileExchange. 0 is not used. */
using PeerNumber = std::uint32_t;

/** The condition of a file transfer. */
enum class TransferStep {
    Waiting,   ///< It waits for the other computer, or for other transfers.
    Question,  ///< The other computer offers the file. Call FileExchange::accept() or stop().
    Active,    ///< The data comes or goes.
    Done,      ///< The complete file is on the disk of the receiver.
    Stopped,   ///< The transfer is not complete, and does not continue.
};

/** One file transfer, for the interface of the program. */
struct FileTransfer {
    TransferNumber number = 0;
    PeerNumber peer = 0;
    bool outgoing = false;  ///< This computer sends the file.
    std::string name;       ///< The name, with folders. For a print job, it is the title.
    std::optional<PrintJob> print = {};  ///< The settings, if this is a print job.
    std::string path;       ///< The full path on this computer. It is empty before a received file is complete.
    std::uint64_t size = 0;
    std::uint64_t position = 0;  ///< The number of bytes that are on the disk of the receiver.
    TransferStep step = TransferStep::Waiting;
    FileStop reason = FileStop::Other;  ///< The cause, for TransferStep::Stopped.

    bool operator==(const FileTransfer&) const = default;
};

/** Receives the events of a FileExchange. */
class FileExchangeListener {
public:
    virtual ~FileExchangeListener() = default;

    /**
     * The list of the transfers changed. The call comes from the thread of the
     * exchange, and not more than 10 times in one second.
     */
    virtual void onTransfersChanged() = 0;

    /**
     * A print job from the other computer is on the disk. Give it to the
     * printer, and then delete the file. The call comes one time for each job,
     * from the thread of the exchange. Do not print in this function.
     * @param job  The transfer. Its path is the file, and its print has the settings.
     */
    virtual void onPrintJob(const FileTransfer& job) { static_cast<void>(job); }
};

/**
 * Sends and receives files for one or more connections.
 *
 * The class connects the disk (FileDesk) with the connections (PeerFiles). It
 * has the list of the transfers, and sends kMaxFileTransfers files at the same
 * time to each connection. The other files wait. Print jobs do not wait for
 * files, and need no question: the program permits them with Feature::Printing.
 *
 * The class has its own thread, which waits for the network if necessary. All
 * other functions, but not leave(), return immediately. All threads can call
 * them, but the thread of the exchange must not call leave().
 *
 * If the FileDesk changes and comes back with the same owner, the transfers
 * continue. With a different owner, they stop.
 */
class FileExchange {
public:
    /**
     * Start the exchange.
     * @param desk      The disk.
     * @param listener  Receives the events. It must exist longer than the exchange.
     */
    FileExchange(std::unique_ptr<FileDesk> desk, FileExchangeListener& listener);

    /** Stop all transfers. The parts of the received files stay. Call leave() before. */
    ~FileExchange();
    FileExchange(const FileExchange&) = delete;
    FileExchange& operator=(const FileExchange&) = delete;

    /**
     * Add a connection.
     * @param files      The connection. It must exist until leave() returns.
     * @param source     The person or the computer at the other side. Refer to FileDesk::receive().
     * @param automatic  True to accept all files without a question.
     * @return The number of the connection.
     */
    PeerNumber join(PeerFiles& files, std::string source, bool automatic);

    /**
     * Remove a connection after the end of its session. The function waits
     * until the exchange does not use the connection. Its transfers stop.
     * @param peer  The connection.
     */
    void leave(PeerNumber peer);

    /**
     * Accept all files of a connection, now and later.
     * @param peer  The connection.
     */
    void acceptAll(PeerNumber peer);

    /**
     * Send a file. If the other computer does not permit files now, the file waits.
     * A print job waits until the client has a printer for its format.
     * @param peer  The connection.
     * @param file  The file. Refer to filesToSend().
     */
    void send(PeerNumber peer, FileToSend file);

    /**
     * Accept an offered file.
     * @param transfer  The transfer.
     */
    void accept(TransferNumber transfer);

    /**
     * Stop a transfer, or refuse an offered file.
     * @param transfer  The transfer.
     */
    void stop(TransferNumber transfer);

    /** Remove the transfers that ended from the list. */
    void clear();

    /** Get the transfers, with the oldest one first. Of those that ended, the list has only the last 1000. */
    std::vector<FileTransfer> transfers() const;

    // The events of a session. FileExchangeEvents calls these functions.

    /** The functions that the other computer permits, or its printer, changed. */
    void onFeaturesChanged(PeerNumber peer);
    /** Refer to PeerListener::onFileOffered(). */
    void onFileOffered(PeerNumber peer, FileId id, const FileInfo& info);
    /** Refer to PeerListener::onFileAccepted(). */
    void onFileAccepted(PeerNumber peer, FileId id, std::uint64_t position);
    /** Refer to PeerListener::onFileData(). */
    void onFileData(PeerNumber peer, FileId id, std::span<const std::uint8_t> data);
    /** Refer to PeerListener::onFileConfirmed(). */
    void onFileConfirmed(PeerNumber peer, FileId id, std::uint64_t position);
    /** Refer to PeerListener::onFileEnded(). */
    void onFileEnded(PeerNumber peer, FileId id);
    /** Refer to PeerListener::onFileSaved(). */
    void onFileSaved(PeerNumber peer, FileId id);
    /** Refer to PeerListener::onFileStopped(). */
    void onFileStopped(PeerNumber peer, FileId id, FileStop reason);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

/**
 * Gives the events of a session to a FileExchange.
 *
 * Use it with SessionListener or rfb::ServerListener as the base class. Call
 * joinFiles() before the session starts, and leaveFiles() after its end.
 */
template <class Listener>
class FileExchangeEvents : public Listener {
public:
    void onFeaturesChanged() override {
        if (exchange_ != nullptr) exchange_->onFeaturesChanged(peer_);
    }
    void onPrinterChanged(const Printer&) override {
        if (exchange_ != nullptr) exchange_->onFeaturesChanged(peer_);
    }
    void onFileOffered(FileId id, const FileInfo& info) override {
        if (exchange_ != nullptr) exchange_->onFileOffered(peer_, id, info);
    }
    void onFileAccepted(FileId id, std::uint64_t position) override {
        if (exchange_ != nullptr) exchange_->onFileAccepted(peer_, id, position);
    }
    void onFileData(FileId id, std::span<const std::uint8_t> data) override {
        if (exchange_ != nullptr) exchange_->onFileData(peer_, id, data);
    }
    void onFileConfirmed(FileId id, std::uint64_t position) override {
        if (exchange_ != nullptr) exchange_->onFileConfirmed(peer_, id, position);
    }
    void onFileEnded(FileId id) override {
        if (exchange_ != nullptr) exchange_->onFileEnded(peer_, id);
    }
    void onFileSaved(FileId id) override {
        if (exchange_ != nullptr) exchange_->onFileSaved(peer_, id);
    }
    void onFileStopped(FileId id, FileStop reason) override {
        if (exchange_ != nullptr) exchange_->onFileStopped(peer_, id, reason);
    }

protected:
    /**
     * Connect the session with an exchange.
     * @param exchange   The exchange.
     * @param files      The files of the session.
     * @param source     The person or the computer at the other side.
     * @param automatic  True to accept all files without a question.
     */
    void joinFiles(FileExchange& exchange, PeerFiles& files, std::string source, bool automatic) {
        peer_ = exchange.join(files, std::move(source), automatic);
        exchange_ = &exchange;
    }

    /** Disconnect the session from its exchange. The function does nothing if there is none. */
    void leaveFiles() {
        if (exchange_ != nullptr) exchange_->leave(peer_);
        exchange_ = nullptr;
    }

    /** Get the number of the session at its exchange, or 0. */
    PeerNumber filePeer() const noexcept { return exchange_ == nullptr ? 0 : peer_; }

private:
    FileExchange* exchange_ = nullptr;
    PeerNumber peer_ = 0;
};

}  // namespace solidvnc
