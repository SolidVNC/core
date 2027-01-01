// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "object_ring.h"

#include <cstring>

#include "solidvnc/base/error.h"

namespace solidvnc::ica {
namespace {

/** The server counts this number of bytes before each object. */
constexpr std::uint32_t kObjectHeader = 4;

/** The space after the end of the ring, for the header and the alignment of an object. */
constexpr std::uint32_t kSlack = 8;

}  // namespace

ObjectRing::ObjectRing(std::uint32_t memoryBits, std::uint32_t countBits, std::uint32_t largest) {
    constexpr std::uint32_t kMaxMemoryBits = 26;
    constexpr std::uint32_t kMaxCountBits = 16;
    if (memoryBits > kMaxMemoryBits || countBits > kMaxCountBits ||
        largest > 1U << kMaxMemoryBits) {
        throw LimitError("The server wants too much memory for pictures.");
    }
    size_ = 1U << memoryBits;
    largest_ = largest;
    memory_.resize(std::size_t{size_} + largest + kSlack);
    entries_.resize(std::size_t{1} << countBits);
}

void ObjectRing::add(WireReader& reader) {
    const Entry entry = allocate(reader.variable());
    reader.read(part(entry.start, entry.length));
}

void ObjectRing::extend(WireReader& reader) {
    const std::uint32_t length = reader.variable();
    Entry& entry = entries_[index(next_ - 1)];
    if (length > largest_ - entry.length) {
        throw ProtocolError("The server sent a picture object that is too large.");
    }
    reader.read(part(entry.start + entry.length, length));
    entry.length += length;
    end_ += length;
}

void ObjectRing::purge(WireReader& reader) {
    const std::uint32_t count = reader.variable();
    if (count > entries_.size()) {
        throw ProtocolError("The server removed objects that are not available.");
    }
    std::uint32_t bits = 0;
    for (std::uint32_t i = 0; i < count; ++i, bits >>= 1) {
        if (i % 8 == 0) bits = reader.u8();
        Entry& old = entries_[index(oldest_++)];
        if (bits & 1) {
            const Entry source = old;
            const Entry target = allocate(source.length);
            // The two parts can overlap.
            std::memmove(part(target.start, target.length).data(),
                         part(source.start, source.length).data(), source.length);
        } else {
            old = {};
        }
    }
}

std::span<const std::uint8_t> ObjectRing::get(std::uint32_t number) const {
    const Entry& entry = entries_[index(number)];
    return std::span(memory_).subspan(entry.start, entry.length);
}

ObjectRing::Entry ObjectRing::allocate(std::uint32_t length) {
    if (length > largest_) {
        throw ProtocolError("The server sent a picture object that is too large.");
    }
    const std::uint32_t aligned = (end_ + 3) & ~std::uint32_t{3};
    const Entry entry{(aligned & (size_ - 1)) + kObjectHeader, length};
    end_ = aligned + kObjectHeader + length;
    entries_[index(next_++)] = entry;
    return entry;
}

std::size_t ObjectRing::index(std::uint32_t number) const {
    if (entries_.empty()) throw ProtocolError("The server did not start the screen.");
    return number & (entries_.size() - 1);
}

}  // namespace solidvnc::ica
