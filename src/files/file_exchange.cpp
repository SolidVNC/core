// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/files/file_exchange.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <future>
#include <map>
#include <mutex>
#include <utility>

#include "task_thread.h"

namespace solidvnc {
namespace {

using Clock = std::chrono::steady_clock;

/** The size of the parts that the desk reads. */
constexpr std::size_t kReadSize = 64 * 1024;

/** The shortest time between two calls of onTransfersChanged(). */
constexpr std::chrono::milliseconds kChangeTime(100);

/** The largest number of ended transfers in the list. */
constexpr std::size_t kMaxEnded = 1000;

/** Tell if a transfer ended. */
bool hasEnded(TransferStep step) { return step == TransferStep::Done || step == TransferStep::Stopped; }

/** One connection. */
struct Peer {
    PeerFiles* files;
    std::string source;
    bool automatic;
    /** The last offer of a file, or of a print job, failed. Wait for a change of the features. */
    bool refusesOffers[2] = {};
};

/** The disk, and if somebody uses it now. */
struct Desk {
    std::unique_ptr<FileDesk> files;
    std::string owner;  ///< It is empty while the desk does no work.
    DeskNumber last = 0;

    /** Get a new number for a file. */
    DeskNumber newNumber() { return ++last; }
};

/**
 * One transfer. The two derived classes have the steps of the two directions.
 * Only the thread of the exchange uses the objects.
 */
class Transfer {
public:
    /**
     * Keep the data.
     * @param state  The first state.
     * @param peer   The connection. It has no files after its end, but then the transfer ended also.
     * @param desk   The disk.
     */
    Transfer(FileTransfer state, Peer& peer, Desk& desk) : state_(std::move(state)), peer_(peer), desk_(desk) {}
    virtual ~Transfer() = default;

    /** Get the state for the program. */
    const FileTransfer& state() const { return state_; }

    /** Tell if the transfer has this number at its connection. */
    bool isPeerTransfer(PeerNumber peer, FileId id) const { return state_.peer == peer && id_ == id && id != 0; }

    /** Tell if the transfer has this number at the desk. */
    bool isDeskFile(DeskNumber number) const { return number_ == number && number != 0; }

    /** Tell if the desk works on the file. */
    bool isOpen() const { return number_ != 0; }

    /** Tell if the transfer uses one of the places for transfers at the same time. */
    bool usesPlace() const { return state_.step != TransferStep::Waiting || id_ != 0 || number_ != 0; }

    /** Open the file at the desk, for the first time or after a change of the desk. */
    virtual void open() = 0;

    /**
     * The desk changed.
     * @param owner  The new owner, or an empty text.
     */
    void changeDesk(const std::string& owner) {
        number_ = 0;
        closed();
        if (owner.empty()) return;
        if (!owner_.empty() && owner != owner_) return stop(FileStop::Interrupted);
        if (!owner_.empty()) open();
    }

    /**
     * Stop the transfer, and tell the other computer.
     * @param reason  The cause.
     */
    void stop(FileStop reason) {
        if (id_ != 0) peer_.files->stop(id_, reason);
        stopped(reason);
    }

    /**
     * The other computer stopped the transfer, or the connection ended.
     * @param reason  The cause.
     */
    void stopped(FileStop reason) {
        if (number_ != 0) desk_.files->close(number_, reason == FileStop::Interrupted);
        number_ = 0;
        state_.reason = reason;
        end(TransferStep::Stopped);
    }

    /** The desk cannot continue. */
    void deskFailed(FileStop reason) {
        number_ = 0;
        stop(reason);
    }

    // The events of one direction. The other direction ignores them.
    virtual void opened(const FileInfo&) {}
    virtual void dataRead(const FileBlock&) {}
    virtual void written(std::uint64_t) {}
    virtual void savedAtDesk(const std::string&) {}
    virtual void accepted(std::uint64_t) {}
    virtual void confirmed(std::uint64_t) {}
    virtual void savedAtPeer() {}
    virtual void dataReceived(const FileBlock&) {}
    virtual void dataEnded() {}
    virtual void accept() {}

protected:
    /** The desk closed the file, because its user changed. */
    virtual void closed() {}

    /** Free the memory at the end. */
    virtual void clear() {}

    /**
     * Get a new number at the desk.
     * @return The number. The function returns 0 while the desk does no work.
     */
    DeskNumber takeNumber() {
        number_ = desk_.owner.empty() ? 0 : desk_.newNumber();
        if (number_ != 0) owner_ = desk_.owner;
        return number_;
    }

    /**
     * End the transfer.
     * @param step  Done or Stopped.
     */
    void end(TransferStep step) {
        id_ = 0;
        state_.step = step;
        clear();
    }

    FileTransfer state_;
    Peer& peer_;
    Desk& desk_;
    FileId id_ = 0;          ///< The number at the connection, or 0.
    DeskNumber number_ = 0;  ///< The number at the desk, or 0.

private:
    std::string owner_;  ///< The owner of the desk when the transfer started.
};

/** Sends a file. */
class Outgoing final : public Transfer {
public:
    using Transfer::Transfer;

    void open() override {
        if (takeNumber() != 0) desk_.files->open(number_, state_.path);
    }

    void opened(const FileInfo& info) override {
        ready_ = true;
        if (id_ != 0) {
            // The desk opened the file again.
            if (info.size != state_.size || info.modified != modified_) return stop(FileStop::Other);
            return read();
        }
        state_.size = info.size;
        modified_ = info.modified;
        id_ = peer_.files->offer({state_.name, info.size, info.modified, state_.print});
        if (id_ != 0) return;
        // Try again when the other computer permits files.
        peer_.refusesOffers[state_.print.has_value()] = true;
        desk_.files->close(std::exchange(number_, 0), false);
        ready_ = false;
    }

    void accepted(std::uint64_t position) override {
        state_.step = TransferStep::Active;
        state_.position = next_ = position;
        read();
    }

    void confirmed(std::uint64_t position) override {
        state_.position = position;
        read();
    }

    void dataRead(const FileBlock& data) override {
        reading_ = false;
        if (data->empty()) return stop(FileStop::Other);  // The file is now shorter.
        // If the other computer stopped the transfer, its event comes later.
        if (!peer_.files->send(id_, *data)) return;
        next_ += data->size();
        read();
    }

    void savedAtPeer() override {
        state_.position = state_.size;
        desk_.files->close(std::exchange(number_, 0), false);
        end(TransferStep::Done);
    }

private:
    void closed() override { ready_ = reading_ = false; }

    /** Read the next part, if the other computer has room for it. */
    void read() {
        if (!ready_ || reading_ || ended_ || state_.step != TransferStep::Active) return;
        if (next_ == state_.size) {
            ended_ = true;
            peer_.files->end(id_);
            return;
        }
        const std::uint64_t room = std::min<std::uint64_t>(peer_.files->room(id_), kReadSize);
        const auto count = static_cast<std::size_t>(std::min(room, state_.size - next_));
        if (count == 0) return;
        reading_ = true;
        desk_.files->read(number_, next_, count);
    }

    std::int64_t modified_ = 0;
    std::uint64_t next_ = 0;  ///< The next byte to send.
    bool ready_ = false;      ///< The desk opened the file.
    bool reading_ = false;    ///< The desk reads a part.
    bool ended_ = false;      ///< All of the data was sent.
};

/** Receives a file. */
class Incoming final : public Transfer {
public:
    /**
     * Keep an offer.
     * @param state  The first state.
     * @param peer   The connection.
     * @param desk   The disk.
     * @param id     The number at the connection.
     * @param info   The properties of the file.
     */
    Incoming(FileTransfer state, Peer& peer, Desk& desk, FileId id, FileInfo info)
        : Transfer(std::move(state), peer, desk), info_(std::move(info)) {
        id_ = id;
    }

    void accept() override {
        if (state_.step != TransferStep::Question) return;
        state_.step = TransferStep::Waiting;
        open();
    }

    void open() override {
        // Without a user of the desk, the program calls this function again later.
        if (takeNumber() != 0) desk_.files->receive(number_, info_, peer_.source);
    }

    void written(std::uint64_t position) override {
        if (!ready_) {
            ready_ = true;
            if (state_.step == TransferStep::Active) return continueAt(position);
            state_.step = TransferStep::Active;
            state_.position = received_ = position;
            peer_.files->accept(id_, position);
            return;
        }
        forget(position);
        peer_.files->confirm(id_, position);
    }

    void dataReceived(const FileBlock& data) override {
        received_ += data->size();
        blocks_.push_back(data);
        if (ready_) desk_.files->write(number_, data);
    }

    void dataEnded() override {
        ended_ = true;
        if (ready_) desk_.files->finish(number_);
    }

    void savedAtDesk(const std::string& path) override {
        number_ = 0;
        state_.path = path;
        state_.position = state_.size;
        peer_.files->saved(id_);
        end(TransferStep::Done);
    }

private:
    void closed() override { ready_ = false; }
    void clear() override { blocks_.clear(); }

    /**
     * Forget the data that is on the disk.
     * @param position  The position after that data.
     */
    void forget(std::uint64_t position) {
        while (!blocks_.empty() && state_.position + blocks_.front()->size() <= position) {
            state_.position += blocks_.front()->size();
            blocks_.pop_front();
        }
    }

    /**
     * Write the data again that the last user of the desk did not write.
     * @param position  The length of the part on the disk.
     */
    void continueAt(std::uint64_t position) {
        if (position < state_.position || position > received_) return stop(FileStop::Interrupted);
        forget(position);
        if (position > state_.position) {
            // The disk has only the start of this block.
            const auto& first = *blocks_.front();
            const auto start = static_cast<std::ptrdiff_t>(position - state_.position);
            blocks_.front() =
                std::make_shared<const std::vector<std::uint8_t>>(first.begin() + start, first.end());
            state_.position = position;
        }
        peer_.files->confirm(id_, position);
        for (const FileBlock& block : blocks_) desk_.files->write(number_, block);
        if (ended_) desk_.files->finish(number_);
    }

    FileInfo info_;
    std::deque<FileBlock> blocks_;  ///< The data after state_.position, which is possibly not on the disk.
    std::uint64_t received_ = 0;    ///< The position after the last block.
    bool ready_ = false;            ///< The desk opened the file.
    bool ended_ = false;            ///< All of the data came.
};

}  // namespace

/** The part with the thread. Only the tasks of the thread use the members without a comment. */
class FileExchange::Impl final : public FileDeskListener {
public:
    /** Refer to FileExchange::FileExchange(). */
    Impl(std::unique_ptr<FileDesk> desk, FileExchangeListener& listener) : listener_(listener) {
        desk_.files = std::move(desk);
        thread_.start([this] { return publish(); });
        desk_.files->start(*this);
    }

    ~Impl() override {
        thread_.stop();
        // The desk can still call this object, and its tasks then stay in the list.
        desk_.files.reset();
    }

    /**
     * Do a function in the thread of the exchange.
     * @param task  The function.
     */
    void post(TaskThread::Task task) {
        thread_.post([this, task = std::move(task)] {
            task();
            changed_ = true;
        });
    }

    /**
     * Do a function for one transfer of a connection, if it is there.
     * @param peer    The connection.
     * @param id      The number of the transfer at the connection.
     * @param action  The function. Its parameter is the Transfer.
     */
    template <class Action>
    void postFor(PeerNumber peer, FileId id, Action action) {
        post([this, peer, id, action = std::move(action)] {
            apply([&](const Transfer& item) { return item.isPeerTransfer(peer, id); }, action);
        });
    }

    /** Refer to FileExchange::join(). */
    PeerNumber join(PeerFiles& files, std::string source, bool automatic) {
        const PeerNumber number = ++lastPeer_;
        post([this, number, peer = Peer{&files, std::move(source), automatic}] { peers_.emplace(number, peer); });
        return number;
    }

    /** Refer to FileExchange::leave(). */
    void leave(PeerNumber peer) {
        std::promise<void> done;
        post([&] {
            for (const auto& [number, transfer] : transfers_) {
                const FileTransfer& state = transfer->state();
                if (state.peer == peer && !hasEnded(state.step)) transfer->stopped(FileStop::Interrupted);
            }
            // The ended transfers keep a reference to the connection, thus only its files go away.
            if (const auto found = peers_.find(peer); found != peers_.end()) found->second.files = nullptr;
            done.set_value();
        });
        done.get_future().wait();
    }

    /** Refer to FileExchange::acceptAll(). */
    void acceptAll(PeerNumber peer) {
        post([this, peer] {
            if (const auto found = peers_.find(peer); found != peers_.end()) found->second.automatic = true;
            for (const auto& [number, transfer] : transfers_) {
                if (transfer->state().peer == peer) transfer->accept();
            }
        });
    }

    /** Refer to FileExchange::send(). */
    void send(PeerNumber peer, FileToSend file) {
        post([this, peer, file = std::move(file)] {
            Peer* const target = findPeer(peer);
            if (target == nullptr) return;
            FileTransfer state = newState(peer, file.name);
            state.outgoing = true;
            state.path = file.path;
            state.print = file.print;
            if (file.print) state.name = file.print->title;
            auto transfer = std::make_unique<Outgoing>(state, *target, desk_);
            if (!file.print && !isSafeFileName(file.name)) transfer->stop(FileStop::Refused);
            transfers_.emplace(state.number, std::move(transfer));
            offerNext(peer);
        });
    }

    /** Refer to FileExchange::onFileOffered(). */
    void offered(PeerNumber peer, FileId id, const FileInfo& info) {
        post([this, peer, id, info] {
            Peer* const source = findPeer(peer);
            if (source == nullptr) return;
            FileTransfer state = newState(peer, info.print ? info.print->title : info.name);
            state.print = info.print;
            state.size = info.size;
            state.step = TransferStep::Question;
            auto transfer = std::make_unique<Incoming>(state, *source, desk_, id, info);
            if (source->automatic || info.print) transfer->accept();
            transfers_.emplace(state.number, std::move(transfer));
        });
    }

    /** Refer to FileExchange::onFeaturesChanged(). */
    void featuresChanged(PeerNumber peer) {
        post([this, peer] {
            Peer* const target = findPeer(peer);
            if (target == nullptr) return;
            std::ranges::fill(target->refusesOffers, false);
            offerNext(peer);
        });
    }

    /**
     * Do a function for a transfer of the list.
     * @param number  The transfer.
     * @param action  The function. Its parameter is the Transfer.
     */
    template <class Action>
    void postForNumber(TransferNumber number, Action action) {
        post([this, number, action = std::move(action)] {
            apply([&](const Transfer& item) { return item.state().number == number; }, action);
        });
    }

    /** Refer to FileExchange::clear(). */
    void clear() { post([this] { removeEnded(0); }); }

    /** Refer to FileExchange::transfers(). */
    std::vector<FileTransfer> list() const {
        const std::scoped_lock lock(mutex_);
        return list_;
    }

    // The results of the desk.

    void onDeskChanged(const std::string& owner) override {
        post([this, owner] {
            desk_.owner = owner;
            for (const auto& [number, transfer] : transfers_) {
                if (hasEnded(transfer->state().step)) continue;
                transfer->changeDesk(owner);
            }
            if (owner.empty()) return;
            for (const auto& [number, transfer] : transfers_) {
                // The program accepted these files while nobody used the desk.
                const FileTransfer& state = transfer->state();
                if (!state.outgoing && state.step == TransferStep::Waiting && !transfer->isOpen()) transfer->open();
            }
            for (const auto& [number, peer] : peers_) offerNext(number);
        });
    }
    void onWritten(DeskNumber number, std::uint64_t position) override {
        postForFile(number, [position](Transfer& item) { item.written(position); });
    }
    void onSaved(DeskNumber number, const std::string& path) override {
        postForFile(number, [path](Transfer& item) { item.savedAtDesk(path); });
    }
    void onOpened(DeskNumber number, const FileInfo& info) override {
        postForFile(number, [info](Transfer& item) { item.opened(info); });
    }
    void onRead(DeskNumber number, FileBlock data) override {
        postForFile(number, [data = std::move(data)](Transfer& item) { item.dataRead(data); });
    }
    void onFailed(DeskNumber number, FileStop reason) override {
        postForFile(number, [reason](Transfer& item) { item.deskFailed(reason); });
    }

private:
    /**
     * Do a function for an open file.
     * @param file    The number at the desk.
     * @param action  The function. Its parameter is the Transfer.
     */
    template <class Action>
    void postForFile(DeskNumber file, Action action) {
        post([this, file, action = std::move(action)] {
            apply([&](const Transfer& item) { return item.isDeskFile(file); }, action);
        });
    }

    /**
     * Do a function for the transfer with a property, if it did not end.
     * @param matches  Tells if this is the transfer.
     * @param action   The function.
     */
    template <class Matches, class Action>
    void apply(Matches matches, const Action& action) {
        const auto found = std::ranges::find_if(transfers_, [&](const auto& item) { return matches(*item.second); });
        if (found == transfers_.end()) return;
        Transfer& transfer = *found->second;
        if (hasEnded(transfer.state().step)) return;
        action(transfer);
        if (hasEnded(transfer.state().step)) {
            const FileTransfer& state = transfer.state();
            if (state.print && !state.outgoing && state.step == TransferStep::Done) listener_.onPrintJob(state);
            offerNext(transfer.state().peer);
            removeEnded(kMaxEnded);
        }
    }

    /**
     * Find a connection that did not end.
     * @param peer  The number.
     * @return The connection, or null.
     */
    Peer* findPeer(PeerNumber peer) {
        const auto found = peers_.find(peer);
        return found == peers_.end() || found->second.files == nullptr ? nullptr : &found->second;
    }

    /**
     * Make the state of a new transfer.
     * @param peer  The connection.
     * @param name  The name of the file.
     */
    FileTransfer newState(PeerNumber peer, const std::string& name) {
        FileTransfer state;
        state.number = ++lastTransfer_;
        state.peer = peer;
        state.name = name;
        return state;
    }

    /**
     * Open the next waiting files for a connection, if there are places.
     * @param peer  The connection.
     */
    void offerNext(PeerNumber peer) {
        offerNext(peer, true);
        offerNext(peer, false);
    }

    /**
     * Open the next waiting files or print jobs for a connection, if there are places.
     * @param peer   The connection.
     * @param print  True for print jobs.
     */
    void offerNext(PeerNumber peer, bool print) {
        const Peer* const target = findPeer(peer);
        if (target == nullptr || target->refusesOffers[print] || desk_.owner.empty()) return;
        const auto isNext = [&](const FileTransfer& state) {
            return state.outgoing && state.peer == peer && state.print.has_value() == print && !hasEnded(state.step);
        };
        int places = kMaxFileTransfers;
        for (const auto& [number, transfer] : transfers_) {
            if (isNext(transfer->state()) && transfer->usesPlace()) --places;
        }
        for (const auto& [number, transfer] : transfers_) {
            if (places <= 0) return;
            if (!isNext(transfer->state()) || transfer->usesPlace()) continue;
            transfer->open();
            --places;
        }
    }

    /**
     * Remove the oldest transfers that ended.
     * @param keep  The number of transfers to keep.
     */
    void removeEnded(std::size_t keep) {
        const auto ended = [](const auto& item) { return hasEnded(item.second->state().step); };
        auto count = static_cast<std::size_t>(std::ranges::count_if(transfers_, ended));
        for (auto item = transfers_.begin(); count > keep && item != transfers_.end();) {
            if (!ended(*item)) {
                ++item;
                continue;
            }
            item = transfers_.erase(item);
            --count;
        }
    }

    /**
     * Give the list to the program, if it changed and the last call is not too new.
     * @return The time until the next call, or 0 if nothing waits.
     */
    std::chrono::milliseconds publish() {
        if (!changed_) return std::chrono::milliseconds(0);
        const auto now = Clock::now();
        const auto next = published_ + kChangeTime;
        if (now < next) return std::chrono::ceil<std::chrono::milliseconds>(next - now);
        changed_ = false;
        published_ = now;
        std::vector<FileTransfer> states;
        states.reserve(transfers_.size());
        for (const auto& [number, transfer] : transfers_) states.push_back(transfer->state());
        {
            const std::scoped_lock lock(mutex_);
            if (states == list_) return std::chrono::milliseconds(0);
            list_ = std::move(states);
        }
        listener_.onTransfersChanged();
        return std::chrono::milliseconds(0);
    }

    FileExchangeListener& listener_;
    Desk desk_;
    std::map<PeerNumber, Peer> peers_;
    std::map<TransferNumber, std::unique_ptr<Transfer>> transfers_;
    TransferNumber lastTransfer_ = 0;
    bool changed_ = false;
    Clock::time_point published_;

    std::atomic<PeerNumber> lastPeer_{0};  ///< All threads use it.
    mutable std::mutex mutex_;
    std::vector<FileTransfer> list_;  ///< The mutex protects it.

    TaskThread thread_;  ///< The last member, because its tasks use the others.
};

FileExchange::FileExchange(std::unique_ptr<FileDesk> desk, FileExchangeListener& listener)
    : impl_(std::make_unique<Impl>(std::move(desk), listener)) {}
FileExchange::~FileExchange() = default;

PeerNumber FileExchange::join(PeerFiles& files, std::string source, bool automatic) {
    return impl_->join(files, std::move(source), automatic);
}
void FileExchange::leave(PeerNumber peer) { impl_->leave(peer); }
void FileExchange::acceptAll(PeerNumber peer) { impl_->acceptAll(peer); }
void FileExchange::send(PeerNumber peer, FileToSend file) { impl_->send(peer, std::move(file)); }
void FileExchange::accept(TransferNumber transfer) {
    impl_->postForNumber(transfer, [](Transfer& item) { item.accept(); });
}
void FileExchange::stop(TransferNumber transfer) {
    impl_->postForNumber(transfer, [](Transfer& item) {
        item.stop(item.state().step == TransferStep::Question ? FileStop::Refused : FileStop::Cancelled);
    });
}
void FileExchange::clear() { impl_->clear(); }
std::vector<FileTransfer> FileExchange::transfers() const { return impl_->list(); }

void FileExchange::onFeaturesChanged(PeerNumber peer) { impl_->featuresChanged(peer); }
void FileExchange::onFileOffered(PeerNumber peer, FileId id, const FileInfo& info) { impl_->offered(peer, id, info); }
void FileExchange::onFileAccepted(PeerNumber peer, FileId id, std::uint64_t position) {
    impl_->postFor(peer, id, [position](Transfer& item) { item.accepted(position); });
}
void FileExchange::onFileData(PeerNumber peer, FileId id, std::span<const std::uint8_t> data) {
    auto block = std::make_shared<const std::vector<std::uint8_t>>(data.begin(), data.end());
    impl_->postFor(peer, id, [block = std::move(block)](Transfer& item) { item.dataReceived(block); });
}
void FileExchange::onFileConfirmed(PeerNumber peer, FileId id, std::uint64_t position) {
    impl_->postFor(peer, id, [position](Transfer& item) { item.confirmed(position); });
}
void FileExchange::onFileEnded(PeerNumber peer, FileId id) {
    impl_->postFor(peer, id, [](Transfer& item) { item.dataEnded(); });
}
void FileExchange::onFileSaved(PeerNumber peer, FileId id) {
    impl_->postFor(peer, id, [](Transfer& item) { item.savedAtPeer(); });
}
void FileExchange::onFileStopped(PeerNumber peer, FileId id, FileStop reason) {
    impl_->postFor(peer, id, [reason](Transfer& item) { item.stopped(reason); });
}

}  // namespace solidvnc
