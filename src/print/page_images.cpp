// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The data is a PWG raster file (PWG 5102.4) in a zstd stream. CUPS can print
// such a file without zstd, thus it is useful for other programs also.
#include "solidvnc/print/page_images.h"

#include <algorithm>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/error.h"
#include "zstd_codec.h"

namespace solidvnc::print {
namespace {

constexpr std::string_view kStart = "RaS2";
constexpr auto kStartSize = static_cast<std::uint32_t>(kStart.size());
constexpr std::size_t kHeaderSize = 1796;
constexpr int kMaxDpi = 9600;

/** The values of the color space. */
constexpr std::uint32_t kGray = 18, kColor = 19;

/** The largest number of pixels for one code, and of equal rows. */
constexpr std::size_t kMaxRun = 128;
constexpr int kMaxEqualRows = 256;

/** The code that makes the remaining part of a row white. */
constexpr std::uint8_t kWhiteEnd = 128;

/** The writer gives data to zstd in parts of this size. Smaller parts need more space. */
constexpr std::size_t kPartSize = 256 * 1024;
constexpr int kLevel = 3;

/**
 * Tell if a format has correct values.
 * @param format  The format.
 */
bool isCorrect(const PageFormat& format) {
    const auto isSide = [](int value) { return value > 0 && value <= kMaxPageSide; };
    return isSide(format.width) && isSide(format.height) && format.dpi > 0 && format.dpi <= kMaxDpi;
}

/**
 * Write the header of a page.
 * @param format  The format.
 * @param out     The destination.
 */
void writeHeader(const PageFormat& format, ByteWriter& out) {
    const std::size_t start = out.size();
    const auto number = [&](int value) { out.u32(static_cast<std::uint32_t>(value)); };
    const auto padTo = [&](std::size_t position) { out.pad(start + position - out.size()); };
    const int pixelBytes = format.color ? 3 : 1;
    out.text("PwgRaster");
    padTo(276);
    number(format.dpi);
    number(format.dpi);
    padTo(340);
    number(1);  // The copies. PrintJob has the correct number.
    padTo(352);
    // The size in points.
    number(format.width * 72 / format.dpi);
    number(format.height * 72 / format.dpi);
    padTo(372);
    number(format.width);
    number(format.height);
    padTo(384);
    number(8);
    number(8 * pixelBytes);
    number(format.width * pixelBytes);
    padTo(400);
    out.u32(format.color ? kColor : kGray);
    padTo(420);
    number(pixelBytes);
    padTo(456);
    number(1);  // The direction of the rows, then of the pixels in a row.
    number(1);
    padTo(kHeaderSize);
}

/**
 * Read the header of a page.
 * @param data  The header.
 * @throws ProtocolError  The program does not know the format.
 */
PageFormat readHeader(const std::uint8_t* data) {
    const auto number = [&](std::size_t position) {
        const std::uint8_t* p = data + position;
        return std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3];
    };
    // A large value becomes an incorrect one.
    const auto limited = [&](std::size_t position) {
        return static_cast<int>(std::min<std::uint32_t>(number(position), 0x7FFFFFFF));
    };
    PageFormat format;
    format.dpi = limited(276);
    format.width = limited(372);
    format.height = limited(376);
    const std::uint32_t colors = number(400);
    format.color = colors == kColor;
    if (!isCorrect(format) || (colors != kColor && colors != kGray) || number(280) != number(276) ||
        number(384) != 8 || number(388) != (format.color ? 24U : 8U) || number(392) != format.rowBytes()) {
        throw ProtocolError("The print job has an incorrect page.");
    }
    return format;
}

/**
 * Tell if two pixels are equal.
 * @tparam kBytes  The bytes of a pixel.
 * @param a        The first pixel. The second one is immediately after it.
 */
template <std::size_t kBytes>
bool equalsNext(const std::uint8_t* a) {
    return std::equal(a, a + kBytes, a + kBytes);
}

/**
 * Compress one row.
 * @tparam kBytes  The bytes of a pixel.
 * @param row      The row.
 * @param out      The destination.
 */
template <std::size_t kBytes>
void writeRow(std::span<const std::uint8_t> row, ByteWriter& out) {
    const std::uint8_t* pixel = row.data();
    for (std::size_t left = row.size() / kBytes; left > 0;) {
        const std::size_t limit = std::min(left, kMaxRun);
        std::size_t count = 1;
        while (count < limit && equalsNext<kBytes>(pixel + (count - 1) * kBytes)) ++count;
        if (count > 1 || limit == 1) {
            out.u8(static_cast<std::uint8_t>(count - 1)).bytes({pixel, kBytes});
        } else {
            // Pixels that are different, until two of them are equal.
            while (count < limit && (count + 1 == left || !equalsNext<kBytes>(pixel + count * kBytes))) ++count;
            out.u8(static_cast<std::uint8_t>(count == 1 ? 0 : 257 - count)).bytes({pixel, count * kBytes});
        }
        pixel += count * kBytes;
        left -= count;
    }
}

/**
 * Decompress one row.
 * @tparam kBytes  The bytes of a pixel.
 * @param in       The source.
 * @param row      The destination.
 */
template <std::size_t kBytes>
void readRow(ByteReader& in, std::span<std::uint8_t> row) {
    while (!row.empty()) {
        const std::uint8_t code = in.u8();
        if (code == kWhiteEnd) return static_cast<void>(std::ranges::fill(row, std::uint8_t{0xFF}));
        const bool equal = code < kWhiteEnd;
        const std::size_t size = (equal ? code + std::size_t{1} : std::size_t{257} - code) * kBytes;
        if (size > row.size()) throw ProtocolError("A page of the print job has an incorrect row.");
        const std::uint8_t* const pixels = in.take(equal ? kBytes : size);
        std::copy_n(pixels, equal ? kBytes : size, row.begin());
        // Each pixel is a copy of the one before, thus the sequence is important.
        for (std::size_t i = kBytes; equal && i < size; ++i) row[i] = row[i - kBytes];
        row = row.subspan(size);
    }
}

/** Decompresses a zstd stream. */
class ZstdInput final : public InputStream {
public:
    /**
     * Make a stream.
     * @param source  The compressed data.
     */
    explicit ZstdInput(InputStream& source)
        : source_(source), expander_(rfb::makeZstdExpander(rfb::kDefaultWindowLog)), buffer_(64 * 1024) {}

    std::size_t readSome(std::span<std::uint8_t> out) override {
        for (;;) {
            if (const std::size_t count = expander_->expand(input_, out)) return count;
            if (!input_.empty()) continue;
            const std::size_t count = source_.readSome(buffer_);
            if (count == 0) return 0;
            input_ = std::span(buffer_).first(count);
        }
    }

private:
    InputStream& source_;
    std::unique_ptr<rfb::Expander> expander_;
    std::vector<std::uint8_t> buffer_;
    std::span<const std::uint8_t> input_;  ///< The data in the buffer that the expander did not use.
};

}  // namespace

// --- The writer ---

/** The data of the writer. */
class PageImageWriter::Impl {
public:
    /**
     * Start the data.
     * @param out  The destination.
     */
    explicit Impl(OutputStream& out) : out_(out) { raster_.text(kStart); }

    /** Refer to PageImageWriter::beginPage(). */
    void beginPage(const PageFormat& format) {
        if (!isCorrect(format)) throw std::invalid_argument("The format of the page is not correct.");
        requireEnd();
        format_ = format;
        left_ = format.height;
        writeHeader(format, raster_);
    }

    /** Refer to PageImageWriter::writeRows(). */
    void writeRows(std::span<const std::uint8_t> rows) {
        const std::size_t size = format_.rowBytes();
        for (; !rows.empty(); rows = rows.subspan(size)) {
            if (left_ == 0 || rows.size() < size) throw std::logic_error("The page does not have these rows.");
            const auto row = rows.first(size);
            if (equalRows_ > 0 && equalRows_ < kMaxEqualRows && std::ranges::equal(row, last_)) {
                ++equalRows_;
            } else {
                writeLast();
                last_.assign(row.begin(), row.end());
                equalRows_ = 1;
            }
            if (--left_ == 0) writeLast();
        }
    }

    /** Refer to PageImageWriter::finish(). */
    void finish() {
        requireEnd();
        compress();
        ByteWriter end;
        zstd_.finish(end);
        out_.write(end.data());
    }

private:
    /** Stop if the page is not complete. */
    void requireEnd() const {
        if (left_ != 0) throw std::logic_error("The page is not complete.");
    }

    /** Write the last row, with the number of rows that are equal. */
    void writeLast() {
        if (equalRows_ == 0) return;
        raster_.u8(static_cast<std::uint8_t>(equalRows_ - 1));
        if (format_.color) writeRow<3>(last_, raster_);
        else writeRow<1>(last_, raster_);
        equalRows_ = 0;
        if (raster_.size() >= kPartSize) compress();
    }

    /** Compress and write the data that waits. */
    void compress() {
        ByteWriter data;
        zstd_.compress(raster_.data(), kLevel, rfb::kDefaultWindowLog, data);
        raster_.clear();
        out_.write(data.data());
    }

    OutputStream& out_;
    rfb::ZstdWriter zstd_;
    ByteWriter raster_;  ///< The data that is not in the zstd stream yet.
    PageFormat format_;
    int left_ = 0;  ///< The rows that the page must get.
    std::vector<std::uint8_t> last_;
    int equalRows_ = 0;  ///< The number of rows that are equal to last_ and are not in raster_.
};

PageImageWriter::PageImageWriter(OutputStream& out) : impl_(std::make_unique<Impl>(out)) {}
PageImageWriter::~PageImageWriter() = default;
void PageImageWriter::beginPage(const PageFormat& format) { impl_->beginPage(format); }
void PageImageWriter::writeRows(std::span<const std::uint8_t> rows) { impl_->writeRows(rows); }
void PageImageWriter::finish() { impl_->finish(); }

// --- The reader ---

/** The data of the reader. */
class PageImageReader::Impl {
public:
    /**
     * Keep the source.
     * @param in           The source.
     * @param compression  Its compression.
     */
    Impl(InputStream& in, PageCompression compression)
        : zstd_(compression == PageCompression::Zstd ? std::make_unique<ZstdInput>(in) : nullptr),
          source_(zstd_ ? *zstd_ : in),
          reader_(source_, kCapacity) {}

    /** Refer to PageImageReader::nextPage(). */
    std::optional<PageFormat> nextPage() {
        if (!started_) {
            if (reader_.string(kStartSize, kStartSize, "the print job") != kStart) {
                throw ProtocolError("The print job does not have pictures of pages.");
            }
            started_ = true;
        }
        while (left_ > 0) readRow(row_);
        if (reader_.buffered() == 0 && source_.isAtEnd()) return std::nullopt;
        format_ = readHeader(reader_.take(kHeaderSize));
        left_ = format_.height;
        equalRows_ = 0;
        row_.resize(format_.rowBytes());
        return format_;
    }

    /** Refer to PageImageReader::readRow(). */
    bool readRow(std::span<std::uint8_t> row) {
        if (left_ == 0) return false;
        if (row.size() != row_.size()) throw std::invalid_argument("The row has an incorrect size.");
        if (equalRows_ == 0) {
            equalRows_ = reader_.u8() + 1;
            if (equalRows_ > left_) throw ProtocolError("A page of the print job has too many rows.");
            if (format_.color) print::readRow<3>(reader_, row_);
            else print::readRow<1>(reader_, row_);
        }
        --equalRows_;
        --left_;
        if (row.data() != row_.data()) std::ranges::copy(row_, row.begin());
        return true;
    }

private:
    /** A stream that can tell if there is more data. */
    class Lookahead final : public InputStream {
    public:
        /**
         * Keep the source.
         * @param source  The source.
         */
        explicit Lookahead(InputStream& source) : source_(source) {}

        std::size_t readSome(std::span<std::uint8_t> out) override {
            if (!next_) return source_.readSome(out);
            out[0] = *next_;
            next_.reset();
            return 1;
        }

        /** Tell if the source has no more data. */
        bool isAtEnd() {
            std::uint8_t byte = 0;
            if (!next_ && source_.readSome({&byte, 1}) == 1) next_ = byte;
            return !next_;
        }

    private:
        InputStream& source_;
        std::optional<std::uint8_t> next_;
    };

    static constexpr std::size_t kCapacity = 64 * 1024;

    std::unique_ptr<InputStream> zstd_;  ///< Null without compression.
    Lookahead source_;
    ByteReader reader_;
    PageFormat format_;
    std::vector<std::uint8_t> row_;
    int left_ = 0;       ///< The rows that the caller did not read.
    int equalRows_ = 0;  ///< The rows after this one that are equal to row_.
    bool started_ = false;
};

PageImageReader::PageImageReader(InputStream& in, PageCompression compression)
    : impl_(std::make_unique<Impl>(in, compression)) {}
PageImageReader::~PageImageReader() = default;
std::optional<PageFormat> PageImageReader::nextPage() { return impl_->nextPage(); }
bool PageImageReader::readRow(std::span<std::uint8_t> row) { return impl_->readRow(row); }

int convertRaster(InputStream& in, OutputStream& out) {
    PageImageReader reader(in, PageCompression::None);
    PageImageWriter writer(out);
    std::vector<std::uint8_t> row;
    int pages = 0;
    for (; const auto format = reader.nextPage(); ++pages) {
        writer.beginPage(*format);
        row.resize(format->rowBytes());
        while (reader.readRow(row)) writer.writeRows(row);
    }
    writer.finish();
    return pages;
}

}  // namespace solidvnc::print
