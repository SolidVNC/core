// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace solidvnc {

/** The formats of a print job. */
enum class PrintFormat : std::uint8_t {
    PageImages = 0,  ///< Pictures of the pages. Refer to print::PageImageReader.
    Pdf = 1,
    Xps = 2,  ///< XPS or OpenXPS.
};

/** The sides of the paper that a print job uses. */
enum class PrintSides : std::uint8_t {
    One = 0,
    TwoLongEdge = 1,   ///< The two sides, to turn the pages as in a book.
    TwoShortEdge = 2,  ///< The two sides, to turn the pages as in a calendar.
};

/** The longest name of a printer, in bytes of UTF-8 text. */
inline constexpr std::size_t kMaxPrinterName = 255;

/** The longest title of a print job, in bytes of UTF-8 text. */
inline constexpr std::size_t kMaxPrintTitle = 1024;

/** The largest number of copies of a print job. */
inline constexpr int kMaxPrintCopies = 999;

/** The printer of the client. */
struct Printer {
    std::string name;       ///< The UTF-8 name. It is empty if there is no printer.
    bool pdf = false;       ///< The client can print PDF files.
    bool xps = false;       ///< The client can print XPS files.
    bool color = true;      ///< The printer has colors.
    bool twoSides = false;  ///< The printer can use the two sides of the paper.
    int dpi = 300;          ///< The dots in 25.4 mm, for page images. 0 if the client does not know it.
    int paperWidth = 2100;  ///< The usual paper, in 0.1 mm, or 0. The default is A4.
    int paperHeight = 2970;

    /**
     * Tell if the client can print a format. All clients can print page images.
     * @param format  The format.
     */
    bool accepts(PrintFormat format) const noexcept {
        if (name.empty()) return false;
        return format == PrintFormat::PageImages || (format == PrintFormat::Pdf && pdf) ||
               (format == PrintFormat::Xps && xps);
    }

    bool operator==(const Printer&) const = default;
};

/** The settings of a print job. */
struct PrintJob {
    std::string title;  ///< The UTF-8 name of the document. It is not a file name.
    PrintFormat format = PrintFormat::PageImages;
    PrintSides sides = PrintSides::One;
    bool color = true;
    int copies = 1;  ///< 1 to kMaxPrintCopies. The client makes the copies.

    bool operator==(const PrintJob&) const = default;
};

}  // namespace solidvnc
