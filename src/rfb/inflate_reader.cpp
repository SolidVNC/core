// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "inflate_reader.h"

#include <algorithm>
#include <climits>
#include <new>

#include <zlib.h>

#include "solidvnc/base/error.h"

namespace solidvnc::rfb {

/** Gives the decompressed data as a stream. */
class InflateReader::Source final : public InputStream {
public:
    Source() {
        if (inflateInit(&zlib_) != Z_OK) throw std::bad_alloc();
    }
    ~Source() override { inflateEnd(&zlib_); }

    /**
     * Set the compressed data.
     * @param source  The reader of the compressed data.
     * @param length  The number of compressed bytes.
     */
    void begin(ByteReader& source, std::uint32_t length) {
        compressed_ = &source;
        remaining_ = length;
        zlib_.avail_in = 0;
    }

    std::size_t readSome(std::span<std::uint8_t> out) override {
        zlib_.next_out = out.data();
        zlib_.avail_out = static_cast<uInt>(std::min<std::size_t>(out.size(), UINT_MAX));
        const uInt before = zlib_.avail_out;
        for (;;) {
            if (zlib_.avail_in == 0 && remaining_ > 0) {
                // zlib reads from the network buffer, thus there is no copy.
                const auto input = compressed_->takeSome(remaining_);
                zlib_.next_in = const_cast<Bytef*>(input.data());
                zlib_.avail_in = static_cast<uInt>(input.size());
                remaining_ -= static_cast<std::uint32_t>(input.size());
            }
            const int code = ::inflate(&zlib_, Z_SYNC_FLUSH);
            // Z_BUF_ERROR tells only that zlib needs more input.
            if (code != Z_OK && code != Z_BUF_ERROR && code != Z_STREAM_END) {
                throw ProtocolError("The compressed data is not correct.");
            }
            if (zlib_.avail_out != before) return before - zlib_.avail_out;
            if (zlib_.avail_in == 0 && remaining_ == 0) {
                if (finishing_) return 0;
                throw ProtocolError("The compressed data is too short.");
            }
            if (code == Z_STREAM_END) {
                throw ProtocolError("There is data after the end of the zlib stream.");
            }
        }
    }

    /** Use all of the compressed data. It must not give more output. */
    void end() {
        finishing_ = true;
        std::uint8_t extra[1];
        const std::size_t got = readSome(extra);
        finishing_ = false;
        if (got != 0) throw ProtocolError("The compressed data is too long.");
    }

    /** Start a new zlib stream. */
    void reset() { inflateReset(&zlib_); }

private:
    z_stream zlib_{};
    ByteReader* compressed_ = nullptr;
    std::uint32_t remaining_ = 0;
    bool finishing_ = false;
};

InflateReader::InflateReader() : source_(std::make_unique<Source>()), reader_(*source_) {}
InflateReader::~InflateReader() = default;

ByteReader& InflateReader::begin(ByteReader& source, std::uint32_t length) {
    source_->begin(source, length);
    return reader_;
}

void InflateReader::end() {
    if (reader_.buffered() != 0) throw ProtocolError("The compressed data is too long.");
    source_->end();
}

void InflateReader::reset() { source_->reset(); }

}  // namespace solidvnc::rfb
