// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "expanding_reader.h"

#include <algorithm>
#include <climits>
#include <new>

#include <zlib.h>

#include "solidvnc/base/error.h"

namespace solidvnc::rfb {
namespace {

/** Decompresses zlib data. */
class ZlibExpander final : public Expander {
public:
    ZlibExpander() {
        if (inflateInit(&zlib_) != Z_OK) throw std::bad_alloc();
    }
    ~ZlibExpander() override { inflateEnd(&zlib_); }
    ZlibExpander(const ZlibExpander&) = delete;
    ZlibExpander& operator=(const ZlibExpander&) = delete;

    std::size_t expand(std::span<const std::uint8_t>& input,
                       std::span<std::uint8_t> output) override {
        zlib_.next_in = const_cast<Bytef*>(input.data());
        zlib_.avail_in = static_cast<uInt>(input.size());
        zlib_.next_out = output.data();
        zlib_.avail_out = static_cast<uInt>(std::min<std::size_t>(output.size(), UINT_MAX));
        const uInt before = zlib_.avail_out;
        const int code = ::inflate(&zlib_, Z_SYNC_FLUSH);
        // Z_BUF_ERROR tells only that zlib needs more input.
        if (code != Z_OK && code != Z_BUF_ERROR && code != Z_STREAM_END) {
            throw ProtocolError("The compressed data is not correct.");
        }
        input = input.last(zlib_.avail_in);
        return before - zlib_.avail_out;
    }

    void reset() override { inflateReset(&zlib_); }

private:
    z_stream zlib_{};
};

}  // namespace

std::unique_ptr<Expander> makeZlibExpander() { return std::make_unique<ZlibExpander>(); }

/** Gives the decompressed data as a stream. */
class ExpandingReader::Source final : public InputStream {
public:
    /**
     * Make a stream.
     * @param expander  The method of decompression.
     */
    explicit Source(std::unique_ptr<Expander> expander) : expander_(std::move(expander)) {}

    /**
     * Set the compressed data.
     * @param source  The reader of the compressed data.
     * @param length  The number of compressed bytes.
     */
    void begin(ByteReader& source, std::uint32_t length) {
        compressed_ = &source;
        remaining_ = length;
        input_ = {};
    }

    std::size_t readSome(std::span<std::uint8_t> out) override {
        for (;;) {
            if (input_.empty() && remaining_ > 0) {
                // The expander reads from the network buffer, thus there is no copy.
                input_ = compressed_->takeSome(remaining_);
                remaining_ -= static_cast<std::uint32_t>(input_.size());
            }
            const std::size_t before = input_.size();
            if (const std::size_t count = expander_->expand(input_, out)) return count;
            if (input_.empty() && remaining_ == 0) {
                if (finishing_) return 0;
                throw ProtocolError("The compressed data is too short.");
            }
            if (!input_.empty() && input_.size() == before) {
                throw ProtocolError("There is data after the end of the compressed data.");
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

    /** Start a new stream of compressed data. */
    void reset() { expander_->reset(); }

private:
    std::unique_ptr<Expander> expander_;
    ByteReader* compressed_ = nullptr;
    std::span<const std::uint8_t> input_;  ///< A part of the network buffer.
    std::uint32_t remaining_ = 0;          ///< The bytes that are not in input_.
    bool finishing_ = false;
};

ExpandingReader::ExpandingReader(std::unique_ptr<Expander> expander)
    : source_(std::make_unique<Source>(std::move(expander))), reader_(*source_) {}
ExpandingReader::~ExpandingReader() = default;

ByteReader& ExpandingReader::begin(ByteReader& source, std::uint32_t length) {
    source_->begin(source, length);
    return reader_;
}

void ExpandingReader::end() {
    if (reader_.buffered() != 0) throw ProtocolError("The compressed data is too long.");
    source_->end();
}

void ExpandingReader::reset() { source_->reset(); }

}  // namespace solidvnc::rfb
