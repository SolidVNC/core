// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the size and the time of page images.
#include <cstdio>

#include "loads.h"
#include "memory_file.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/print/page_images.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/** The size of an A4 page with 300 dots in 25.4 mm. */
constexpr Size kPage{2480, 3508};

/**
 * Write and read one page, and print the results.
 * @param name     The name of the load.
 * @param picture  The page.
 */
void measure(const char* name, const Framebuffer& picture) {
    const print::PageFormat format{kPage.width, kPage.height, 300, true};
    Bytes rows;
    rows.reserve(format.rowBytes() * static_cast<std::size_t>(format.height));
    for (int y = 0; y < format.height; ++y) {
        const Pixel* row = picture.row(y);
        for (int x = 0; x < format.width; ++x) {
            for (const int shift : {16, 8, 0}) rows.push_back(static_cast<std::uint8_t>(row[x] >> shift));
        }
    }
    Bytes file;
    const double write = fastest(5, [&] {
        file.clear();
        MemoryFile out(file);
        print::PageImageWriter writer(out);
        writer.beginPage(format);
        writer.writeRows(rows);
        writer.finish();
    });
    const double read = fastest(5, [&] {
        ReplayStream in(file);
        print::PageImageReader reader(in);
        reader.nextPage();
        for (Bytes row(format.rowBytes()); reader.readRow(row);) {}
    });
    std::printf("%-8s %9zu %9zu %9.1f %9.1f\n", name, rows.size() / 1024, file.size() / 1024, write, read);
}

}  // namespace

/** Measure pages with different contents. */
int main() {
    std::printf("%-8s %9s %9s %9s %9s\n", "page", "pixels KB", "file KB", "write ms", "read ms");
    Framebuffer white;
    white.resize(kPage);
    white.fill({0, 0, kPage.width, kPage.height}, 0xFFFFFF);
    measure("white", white);
    measure("text", textScreen(kPage));
    measure("photo", photoScreen(kPage));
    return 0;
}
