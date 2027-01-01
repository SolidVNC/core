// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "file_table.h"

#include <algorithm>
#include <string>
#include <utility>

#include "messages.h"
#include "peer_text.h"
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
    kPrintOffer = 8,
};

/**
 * Start a message.
 * @param type  The type.
 * @param id    The transfer.
 */
ByteWriter makeMessage(Type type, FileId id) { return std::move(ByteWriter().u8(type).u32(id)); }

/**
 * Make a message that offers a file or a print job.
 * @param id    The transfer.
 * @param info  The properties.
 */
ByteWriter makeOffer(FileId id, const FileInfo& info) {
    ByteWriter message = makeMessage(info.print ? kPrintOffer : kOffer, id);
    message.u64(info.size);
    message.u64(static_cast<std::uint64_t>(info.modified));
    if (!info.print) return std::move(message.text(info.name));
    const PrintJob& job = *info.print;
    message.u8(static_cast<std::uint8_t>(job.format)).u8(static_cast<std::uint8_t>(job.sides));
    message.u8(job.color ? 1 : 0).u16(static_cast<std::uint16_t>(job.copies));
    return std::move(message.text(std::string_view(job.title).substr(0, kMaxPrintTitle)));
}

/**
 * Read the values that all offers have.
 * @param data  The data after the number. It has 16 bytes or more.
 * @return The size and the time.
 */
FileInfo readSizeAndTime(std::span<const std::uint8_t> data) {
    FileInfo info;
    info.size = readNumber(data.first(8));
    info.modified = static_cast<std::int64_t>(readNumber(data.subspan(8, 8)));
    return info;
}

/**
 * Get a file name for a print job. The title is not safe for a file name.
 * @param format  The format.
 */
const char* printFileName(PrintFormat format) {
    switch (format) {
        case PrintFormat::Pdf: return "print.pdf";
        case PrintFormat::Xps: return "print.xps";
        default: return "print.svp";
    }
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

bool FileTable::permits(bool outgoing, bool print) const {
    const bool toServer = outgoing == (side_ == PeerSide::Client);
    if (print) return !toServer && has(output_.features(), Feature::Printing);
    return has(output_.features(), toServer ? Feature::FilesToServer : Feature::FilesToClient);
}

bool FileTable::hasPlace(bool outgoing, bool print) const {
    return std::ranges::count_if(transfers_, [&](const auto& item) {
               return isOutgoing(item.first) == outgoing && item.second.print == print;
           }) < kMaxFileTransfers;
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
    const bool print = info.print.has_value();
    if (print ? info.print->copies < 1 || info.print->copies > kMaxPrintCopies : !isSafeFileName(info.name)) {
        return 0;
    }
    return change([&]() -> FileId {
        if (!permits(true, print) || !hasPlace(true, print)) return 0;
        if (print && !output_.canPrint(info.print->format)) return 0;
        const FileId id = nextId_;
        nextId_ += 2;
        Transfer& transfer = transfers_[id];
        transfer.size = info.size;
        transfer.print = print;
        output_.sendFileMessage(makeOffer(id, info));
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
        transfer->activate(position, limit);
        ByteWriter message = makeMessage(kAccept, id);
        message.u64(position);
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
        message.u64(position);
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
        if (!permits(isOutgoing(id), transfer.print)) closed.push_back(id);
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
    if (type < kOffer || type > kPrintOffer) return;
    require(data.size() >= 4);
    const auto id = static_cast<FileId>(readNumber(data.first(4)));
    data = data.subspan(4);
    // Without a permission, there are no transfers. Thus only the offers need this check.
    const bool print = type == kPrintOffer;
    if ((print || type == kOffer) && !permits(isOutgoing(id), print)) return;
    switch (type) {
        case kOffer: return readOffer(id, data);
        case kPrintOffer: return readPrintOffer(id, data);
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
    require(data.size() >= 16);
    FileInfo info = readSizeAndTime(data);
    info.name.assign(data.begin() + 16, data.end());
    addOffer(id, info, isSafeFileName(info.name));
}

void FileTable::readPrintOffer(FileId id, std::span<const std::uint8_t> data) {
    require(data.size() >= 21);
    FileInfo info = readSizeAndTime(data);
    data = data.subspan(16);
    const std::uint8_t sides = data[1];
    PrintJob job;
    job.format = static_cast<PrintFormat>(data[0]);
    // A newer version can have more values.
    if (sides <= static_cast<std::uint8_t>(PrintSides::TwoShortEdge)) job.sides = static_cast<PrintSides>(sides);
    job.color = data[2] != 0;
    job.copies = static_cast<int>(readNumber(data.subspan(3, 2)));
    job.title = readText(data.subspan(5, std::min(data.size() - 5, kMaxPrintTitle)));
    info.name = printFileName(job.format);
    const bool wanted = job.copies >= 1 && job.copies <= kMaxPrintCopies && output_.canPrint(job.format);
    info.print = std::move(job);
    addOffer(id, info, wanted);
}

void FileTable::addOffer(FileId id, const FileInfo& info, bool wanted) {
    require(!isOutgoing(id) && id != 0);
    {
        const bool print = info.print.has_value();
        const std::scoped_lock lock(mutex_);
        require(hasPlace(false, print) && !transfers_.contains(id));
        if (!wanted) {
            return output_.sendFileMessage(
                makeMessage(kStop, id).u8(static_cast<std::uint8_t>(FileStop::Refused)));
        }
        Transfer& transfer = transfers_[id];
        transfer.size = info.size;
        transfer.print = print;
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
        transfer->activate(position, limit);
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
