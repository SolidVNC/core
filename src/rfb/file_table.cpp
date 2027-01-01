// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "file_table.h"

#include <algorithm>
#include <string>
#include <utility>

#include "messages.h"
#include "solidvnc/base/error.h"

namespace solidvnc::rfb {
namespace {

constexpr std::size_t kPartSize = 32 * 1024;

/** The types of the messages. */
enum Type : std::uint8_t {
    kOffer = 1,
    kAccept = 2,
    kData = 3,
    kReceived = 4,
    kEnd = 5,
    kStop = 6,
    kSaved = 7,
};

/**
 * Start a message.
 * @param type  The type.
 * @param id    The transfer.
 */
ByteWriter makeMessage(Type type, FileId id) { return std::move(ByteWriter().u8(type).u32(id)); }

/**
 * Add a 64-bit value.
 * @param out    The message.
 * @param value  The value.
 */
void putU64(ByteWriter& out, std::uint64_t value) {
    out.u32(static_cast<std::uint32_t>(value >> 32)).u32(static_cast<std::uint32_t>(value));
}

/** Stop because the other side does not obey the protocol. */
[[noreturn]] void failTransfer() {
    throw ProtocolError("The other computer sent an incorrect message about a file.");
}

/**
 * Stop if a condition is not true.
 * @param condition  The condition.
 */
void require(bool condition) {
    if (!condition) failTransfer();
}

}  // namespace

// --- Functions of the program ---

bool FileTable::permits(bool outgoing) const {
    const bool toServer = outgoing == (side_ == PeerSide::Client);
    return has(output_.features(), toServer ? Feature::FilesToServer : Feature::FilesToClient);
}

int FileTable::count(bool outgoing) const {
    return static_cast<int>(std::ranges::count_if(
        transfers_, [&](const auto& item) { return isOutgoing(item.first) == outgoing; }));
}

FileTable::Transfer* FileTable::find(FileId id, bool outgoing, Step step) {
    const auto found = transfers_.find(id);
    return found != transfers_.end() && isOutgoing(id) == outgoing && found->second.step == step
               ? &found->second
               : nullptr;
}

std::uint64_t FileTable::roomOf(const Transfer& transfer) {
    // A large limit of the other side must not use much memory on this side.
    const std::uint64_t limit = std::min(transfer.limit, kFileLimit);
    return std::min(limit - std::min(limit, transfer.position - transfer.confirmed),
                    transfer.size - transfer.position);
}

template <class Action>
auto FileTable::change(Action action) {
    std::unique_lock lock(mutex_);
    const auto result = action();
    lock.unlock();
    if (result) output_.sendNow();
    return result;
}

FileId FileTable::offer(const FileInfo& info) {
    if (!isSafeFileName(info.name)) return 0;
    return change([&]() -> FileId {
        if (!permits(true) || count(true) >= kMaxFileTransfers) return 0;
        const FileId id = nextId_;
        nextId_ += 2;
        transfers_[id].size = info.size;
        ByteWriter message = makeMessage(kOffer, id);
        putU64(message, info.size);
        putU64(message, static_cast<std::uint64_t>(info.modified));
        output_.sendFileMessage(message.text(info.name));
        return id;
    });
}

std::size_t FileTable::room(FileId id) const {
    const std::scoped_lock lock(mutex_);
    const auto found = transfers_.find(id);
    const bool active = found != transfers_.end() && isOutgoing(id) &&
                        found->second.step == Step::Active;
    return active ? static_cast<std::size_t>(roomOf(found->second)) : 0;
}

bool FileTable::send(FileId id, std::span<const std::uint8_t> data) {
    return change([&] {
        Transfer* const transfer = find(id, true, Step::Active);
        if (transfer == nullptr || data.size() > roomOf(*transfer)) return false;
        transfer->position += data.size();
        for (auto rest = data; !rest.empty();) {
            const auto part = rest.first(std::min(rest.size(), kPartSize));
            output_.sendFilePart(id, makeMessage(kData, id).bytes(part));
            rest = rest.subspan(part.size());
        }
        return true;
    });
}

bool FileTable::end(FileId id) {
    return change([&] {
        Transfer* const transfer = find(id, true, Step::Active);
        if (transfer == nullptr || transfer->position != transfer->size) return false;
        transfer->step = Step::Ended;
        output_.sendFilePart(id, makeMessage(kEnd, id));
        return true;
    });
}

bool FileTable::accept(FileId id, std::uint64_t position, std::uint32_t limit) {
    return change([&] {
        Transfer* const transfer = find(id, false, Step::Offered);
        if (transfer == nullptr || position > transfer->size || limit == 0) return false;
        *transfer = {transfer->size, position, position, limit, Step::Active};
        ByteWriter message = makeMessage(kAccept, id);
        putU64(message, position);
        output_.sendFileMessage(message.u32(limit));
        return true;
    });
}

bool FileTable::confirm(FileId id, std::uint64_t position) {
    return change([&] {
        Transfer* transfer = find(id, false, Step::Active);
        if (transfer == nullptr) transfer = find(id, false, Step::Ended);
        if (transfer == nullptr || position > transfer->position ||
            position < transfer->confirmed) {
            return false;
        }
        // After the end, the sender does not wait for room, thus it needs no message.
        if (position == transfer->confirmed || transfer->step == Step::Ended) return true;
        transfer->confirmed = position;
        ByteWriter message = makeMessage(kReceived, id);
        putU64(message, position);
        output_.sendFileMessage(message);
        return true;
    });
}

bool FileTable::saved(FileId id) {
    return change([&] {
        if (find(id, false, Step::Ended) == nullptr) return false;
        transfers_.erase(id);
        output_.sendFileMessage(makeMessage(kSaved, id));
        return true;
    });
}

bool FileTable::remove(FileId id, FileStop reason) {
    if (transfers_.erase(id) == 0) return false;
    output_.removeFileParts(id);
    output_.sendFileMessage(makeMessage(kStop, id).u8(static_cast<std::uint8_t>(reason)));
    return true;
}

bool FileTable::stop(FileId id, FileStop reason) {
    return change([&] { return remove(id, reason); });
}

std::vector<FileId> FileTable::close() {
    const std::scoped_lock lock(mutex_);
    std::vector<FileId> closed;
    for (const auto& [id, transfer] : transfers_) {
        if (!permits(isOutgoing(id))) closed.push_back(id);
    }
    // The stop messages are necessary if a side permits the files again before
    // the other side knows that they were not permitted.
    for (const FileId id : closed) remove(id, FileStop::Refused);
    return closed;
}

void FileTable::clear() {
    const std::scoped_lock lock(mutex_);
    transfers_.clear();
}

// --- Messages of the other side ---

void FileTable::read(std::uint8_t type, std::span<const std::uint8_t> data) {
    if (type < kOffer || type > kSaved) return;
    require(data.size() >= 4);
    const auto id = static_cast<FileId>(readNumber(data.first(4)));
    data = data.subspan(4);
    if (!permits(isOutgoing(id))) return;
    switch (type) {
        case kOffer: return readOffer(id, data);
        case kAccept: return readAccept(id, data);
        case kData: return readData(id, data);
        case kReceived: return readReceived(id, data);
        case kEnd: return readEnd(id);
        case kStop: return readStop(id, data);
        default: return readSaved(id);
    }
}

// This side can stop a transfer before the other side knows it. Thus a message
// for a transfer that is not in the table is not an error.

void FileTable::readOffer(FileId id, std::span<const std::uint8_t> data) {
    require(data.size() >= 16 && !isOutgoing(id) && id != 0);
    FileInfo info;
    info.size = readNumber(data.first(8));
    info.modified = static_cast<std::int64_t>(readNumber(data.subspan(8, 8)));
    info.name.assign(data.begin() + 16, data.end());
    {
        const std::scoped_lock lock(mutex_);
        require(count(false) < kMaxFileTransfers && !transfers_.contains(id));
        if (!isSafeFileName(info.name)) {
            return output_.sendFileMessage(
                makeMessage(kStop, id).u8(static_cast<std::uint8_t>(FileStop::Refused)));
        }
        transfers_[id].size = info.size;
    }
    listener_.onFileOffered(id, info);
}

void FileTable::readAccept(FileId id, std::span<const std::uint8_t> data) {
    require(data.size() >= 12 && isOutgoing(id));
    const std::uint64_t position = readNumber(data.first(8));
    const auto limit = static_cast<std::uint32_t>(readNumber(data.subspan(8, 4)));
    {
        const std::scoped_lock lock(mutex_);
        if (!transfers_.contains(id)) return;
        Transfer* const transfer = find(id, true, Step::Offered);
        require(transfer != nullptr && position <= transfer->size && limit != 0);
        *transfer = {transfer->size, position, position, limit, Step::Active};
    }
    listener_.onFileAccepted(id, position);
}

void FileTable::readData(FileId id, std::span<const std::uint8_t> data) {
    require(!data.empty() && !isOutgoing(id));
    {
        const std::scoped_lock lock(mutex_);
        if (!transfers_.contains(id)) return;
        Transfer* const transfer = find(id, false, Step::Active);
        require(transfer != nullptr && data.size() <= transfer->size - transfer->position &&
                transfer->position + data.size() - transfer->confirmed <= transfer->limit);
        transfer->position += data.size();
    }
    listener_.onFileData(id, data);
}

void FileTable::readReceived(FileId id, std::span<const std::uint8_t> data) {
    require(data.size() >= 8 && isOutgoing(id));
    const std::uint64_t position = readNumber(data.first(8));
    {
        const std::scoped_lock lock(mutex_);
        const auto found = transfers_.find(id);
        if (found == transfers_.end()) return;
        Transfer& transfer = found->second;
        require(transfer.step != Step::Offered && position <= transfer.position &&
                position >= transfer.confirmed);
        transfer.confirmed = position;
    }
    listener_.onFileConfirmed(id, position);
}

void FileTable::readEnd(FileId id) {
    require(!isOutgoing(id));
    {
        const std::scoped_lock lock(mutex_);
        if (!transfers_.contains(id)) return;
        Transfer* const transfer = find(id, false, Step::Active);
        require(transfer != nullptr && transfer->position == transfer->size);
        transfer->step = Step::Ended;
    }
    listener_.onFileEnded(id);
}

void FileTable::readSaved(FileId id) {
    require(isOutgoing(id));
    {
        const std::scoped_lock lock(mutex_);
        if (!transfers_.contains(id)) return;
        require(find(id, true, Step::Ended) != nullptr);
        transfers_.erase(id);
    }
    listener_.onFileSaved(id);
}

void FileTable::readStop(FileId id, std::span<const std::uint8_t> data) {
    require(!data.empty());
    {
        const std::scoped_lock lock(mutex_);
        if (transfers_.erase(id) == 0) return;
        output_.removeFileParts(id);
    }
    const auto other = static_cast<std::uint8_t>(FileStop::Other);
    listener_.onFileStopped(id, static_cast<FileStop>(std::min(data[0], other)));
}

}  // namespace solidvnc::rfb
