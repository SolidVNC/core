// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/recording.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string_view>

#include "solidvnc/base/byte_writer.h"

namespace solidvnc {
namespace {

constexpr std::string_view kMagic = "SVNCREC1";
constexpr std::uint32_t kMaxBlock = 64 * 1024 * 1024;

}  // namespace

RecordingStream::RecordingStream(std::unique_ptr<Stream> inner, std::ostream& file)
    : inner_(std::move(inner)), file_(file) {
    file_.write(kMagic.data(), kMagic.size());
}

void RecordingStream::record(char direction, std::span<const std::uint8_t> data) {
    ByteWriter header;
    header.u8(static_cast<std::uint8_t>(direction)).u32(static_cast<std::uint32_t>(data.size()));
    const std::scoped_lock lock(mutex_);
    file_.write(reinterpret_cast<const char*>(header.data().data()),
                static_cast<std::streamsize>(header.data().size()));
    file_.write(reinterpret_cast<const char*>(data.data()),
                static_cast<std::streamsize>(data.size()));
}

std::size_t RecordingStream::readSome(std::span<std::uint8_t> out) {
    const std::size_t got = inner_->readSome(out);
    if (got > 0) record('S', out.first(got));
    return got;
}

void RecordingStream::write(std::span<const std::uint8_t> data) {
    record('C', data);
    inner_->write(data);
}

ReplayStream::ReplayStream(std::istream& file) {
    char magic[kMagic.size()];
    if (!file.read(magic, sizeof magic) || std::string_view(magic, sizeof magic) != kMagic) {
        throw std::runtime_error("The file is not a SolidVNC recording.");
    }
    std::uint8_t header[5];
    while (file.read(reinterpret_cast<char*>(header), sizeof header)) {
        const std::uint32_t size = std::uint32_t{header[1]} << 24 | std::uint32_t{header[2]} << 16 |
                                   std::uint32_t{header[3]} << 8 | header[4];
        if (size > kMaxBlock || (header[0] != 'S' && header[0] != 'C')) {
            throw std::runtime_error("The recording has a block that is not correct.");
        }
        std::vector<std::uint8_t>& target = header[0] == 'S' ? server_ : client_;
        const std::size_t start = target.size();
        target.resize(start + size);
        if (!file.read(reinterpret_cast<char*>(target.data() + start), size)) {
            throw std::runtime_error("The recording is not complete.");
        }
    }
}

std::size_t ReplayStream::readSome(std::span<std::uint8_t> out) {
    const std::size_t count = std::min(out.size(), server_.size() - position_);
    if (count > 0) std::memcpy(out.data(), server_.data() + position_, count);
    position_ += count;
    return count;
}

void ReplayStream::write(std::span<const std::uint8_t> data) {
    written_.insert(written_.end(), data.begin(), data.end());
}

}  // namespace solidvnc
