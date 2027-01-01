// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

#include "solidvnc/base/stream.h"

/**
 * The format PrintFormat::PageImages: pictures of the pages of a print job.
 *
 * The format is for a client that cannot print PDF or XPS, for example on an old
 * system. The writer and the reader keep only some rows in memory, and not the
 * full page. docs/printing.md has the format.
 */
namespace solidvnc::print {

/** The longest side of a page, in pixels. */
inline constexpr int kMaxPageSide = 65535;

/** The format of one page. */
struct PageFormat {
    int width = 0;  ///< In pixels.
    int height = 0;
    int dpi = 300;      ///< The pixels in 25.4 mm, 1 to 9600.
    bool color = true;  ///< The pixels are red, green and blue (3 bytes), or gray (1 byte).

    /** Get the number of bytes in a row. There are no bytes between the rows. */
    std::size_t rowBytes() const noexcept { return static_cast<std::size_t>(width) * (color ? 3 : 1); }

    bool operator==(const PageFormat&) const = default;
};

/** Writes pages. */
class PageImageWriter {
public:
    /**
     * Start a print job.
     * @param out  The destination, for example createDiskStream(). It must exist
     *             longer than the writer.
     */
    explicit PageImageWriter(OutputStream& out);
    ~PageImageWriter();

    /**
     * Start the next page.
     * @param format  The format.
     * @throws std::invalid_argument  The format is not correct.
     * @throws std::logic_error       The page before is not complete.
     */
    void beginPage(const PageFormat& format);

    /**
     * Write the next rows of the page, from the top to the bottom.
     * @param rows  One or more complete rows.
     * @throws std::logic_error  The page does not have so many rows.
     */
    void writeRows(std::span<const std::uint8_t> rows);

    /**
     * End the print job. Without this call, the data is not complete.
     * @throws std::logic_error  The last page is not complete.
     */
    void finish();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

/** The compression of the data that a PageImageReader reads. */
enum class PageCompression {
    Zstd,  ///< PrintFormat::PageImages.
    None,  ///< A plain PWG raster file, for example from CUPS.
};

/** Reads pages. The data can come from a computer that is not safe. */
class PageImageReader {
public:
    /**
     * Start to read a print job.
     * @param in  The source, for example openDiskStream(). It must exist longer
     *            than the reader.
     * @param compression  The compression of the source.
     */
    explicit PageImageReader(InputStream& in, PageCompression compression = PageCompression::Zstd);
    ~PageImageReader();

    /**
     * Go to the next page. The function ignores the rows that remain.
     * @return The format, or nothing after the last page.
     * @throws Error  The data is not correct or not complete.
     */
    std::optional<PageFormat> nextPage();

    /**
     * Read the next row of the page.
     * @param row  The destination, with PageFormat::rowBytes() bytes.
     * @return False if there are no more rows. The destination then does not change.
     * @throws Error                  The data is not correct or not complete.
     * @throws std::invalid_argument  The destination has an incorrect size.
     */
    bool readRow(std::span<std::uint8_t> row);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

/**
 * Change a plain PWG raster file to PrintFormat::PageImages. The pages must have
 * the colors sRGB or gray, with 8 bits. The function examines all of the data.
 * @param in   The PWG raster file, for example from an IPP client.
 * @param out  The destination. After an exception, its data is not complete.
 * @return The number of pages. It can be 0.
 * @throws Error  The data is not correct or not complete.
 */
int convertRaster(InputStream& in, OutputStream& out);

}  // namespace solidvnc::print
