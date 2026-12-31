// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/byte_reader.h"

#include <algorithm>
#include <cstring>

#include "solidvnc/base/error.h"

namespace solidvnc {

ByteReader::ByteReader(InputStream& source, std::size_t capacity)
    : source_(&source), buffer_(capacity) {}

void ByteReader::setSource(InputStream& source) {
    // Data that came before the encryption can be from an attacker.
    if (buffered() != 0) throw ProtocolError("The other computer sent data before the encryption started.");
    source_ = &source;
}

void ByteReader::fill(std::size_t count) {
    if (count > buffer_.size()) throw std::length_error("ByteReader: the request is too large");
    if (begin_ == end_) {
        begin_ = end_ = 0;
    } else if (buffer_.size() - begin_ < count) {
        // Move the remaining bytes to the start, so that the request fits.
        std::memmove(buffer_.data(), buffer_.data() + begin_, end_ - begin_);
        end_ -= begin_;
        begin_ = 0;
    }
    while (end_ - begin_ < count) {
        const std::size_t got = source_->readSome(std::span(buffer_).subspan(end_));
        if (got == 0) throw ServerClosedError("The data stream ended too early.");
        end_ += got;
    }
}

std::span<const std::uint8_t> ByteReader::takeSome(std::size_t limit) {
    if (begin_ == end_) fill(1);
    const std::size_t count = std::min(limit, end_ - begin_);
    return {take(count), count};
}

void ByteReader::read(std::span<std::uint8_t> out) {
    const std::size_t ready = std::min(out.size(), end_ - begin_);
    if (ready > 0) std::memcpy(out.data(), take(ready), ready);
    out = out.subspan(ready);
    // Put large blocks directly in the destination. This prevents one copy.
    while (out.size() >= buffer_.size() / 4) {
        const std::size_t got = source_->readSome(out);
        if (got == 0) throw ServerClosedError("The data stream ended too early.");
        out = out.subspan(got);
    }
    if (!out.empty()) std::memcpy(out.data(), take(out.size()), out.size());
}

void ByteReader::skip(std::uint64_t count) {
    while (count > 0) {
        const auto limit = static_cast<std::size_t>(std::min<std::uint64_t>(count, capacity()));
        count -= takeSome(limit).size();
    }
}

std::string ByteReader::string(std::uint32_t length, std::uint32_t limit, const char* what) {
    if (length > limit) throw LimitError(std::string("Too long: ") + what);
    std::string text(length, '\0');
    read({reinterpret_cast<std::uint8_t*>(text.data()), text.size()});
    return text;
}

}  // namespace solidvnc
