// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

#include "memory_file.h"
#include "solidvnc/base/disk_stream.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/files.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/print/page_images.h"
#include "temporary_directory.h"
#include "zstd_codec.h"

using namespace solidvnc;
using namespace solidvnc::print;
using namespace solidvnc::test;

namespace {

/** One page. */
struct Page {
    PageFormat format;
    Bytes pixels;
};

/**
 * Make a page with equal and different pixels and rows.
 * @param format  The format.
 */
Page makePage(const PageFormat& format) {
    Page page{format, Bytes(format.rowBytes() * static_cast<std::size_t>(format.height), 0xFF)};
    std::uint32_t value = 1;
    const std::size_t step = format.color ? 3 : 1;
    for (std::size_t i = 0; i < page.pixels.size(); ++i) {
        const std::size_t x = i % format.rowBytes() / step;
        const std::size_t y = i / format.rowBytes();
        value = value * 1664525 + 1013904223;
        // A white part, equal pixels of two lengths, and pixels without a sequence.
        if (y % 7 == 3 || (y > 300 && y < 600) || x < 5) continue;
        if (x % 400 < 200) page.pixels[i] = static_cast<std::uint8_t>(x / 2 * 7 + i % step);
        else if (x % 400 < 350) page.pixels[i] = static_cast<std::uint8_t>(value >> 24);
        else page.pixels[i] = static_cast<std::uint8_t>(y);
    }
    return page;
}

/**
 * Write pages to memory.
 * @param pages  The pages.
 */
Bytes write(const std::vector<Page>& pages) {
    Bytes file;
    MemoryFile out(file);
    PageImageWriter writer(out);
    for (const Page& page : pages) {
        writer.beginPage(page.format);
        // The first call has one row, and the second one has all others.
        const std::size_t first = page.format.rowBytes();
        writer.writeRows(std::span(page.pixels).first(first));
        writer.writeRows(std::span(page.pixels).subspan(first));
    }
    writer.finish();
    return file;
}

/**
 * Read the next page.
 * @param reader  The reader.
 */
Page read(PageImageReader& reader) {
    const auto format = reader.nextPage();
    REQUIRE(format.has_value());
    Page page{*format, {}};
    for (Bytes row(format->rowBytes()); reader.readRow(row);) {
        page.pixels.insert(page.pixels.end(), row.begin(), row.end());
    }
    return page;
}

/**
 * Compress a PWG raster file.
 * @param raster  The file.
 */
Bytes compress(const Bytes& raster) {
    rfb::ZstdWriter zstd;
    ByteWriter out;
    zstd.compress(raster, 1, rfb::kDefaultWindowLog, out);
    zstd.finish(out);
    return {out.data().begin(), out.data().end()};
}

/**
 * Decompress a print job.
 * @param file  The print job.
 */
Bytes decompress(const Bytes& file) {
    Bytes raster(1'000'000);
    std::span<const std::uint8_t> input(file);
    raster.resize(rfb::makeZstdExpander(rfb::kDefaultWindowLog)->expand(input, raster));
    return raster;
}

/**
 * Read all pages.
 * @param file  The print job.
 */
void readAll(const Bytes& file) {
    ReplayStream stream(file);
    PageImageReader reader(stream);
    while (reader.nextPage()) {}
}

}  // namespace

TEST_CASE("The pages of a print job do not change") {
    const std::vector<Page> pages{
        makePage({1240, 700, 150, true}),  makePage({1, 1, 1, true}),   makePage({2, 3, 9600, false}),
        makePage({2481, 650, 300, false}), makePage({129, 20, 72, true}),
    };
    const Bytes file = write(pages);
    ReplayStream stream(file);
    PageImageReader reader(stream);
    for (const Page& page : pages) {
        const Page result = read(reader);
        CHECK(result.format == page.format);
        CHECK((result.pixels == page.pixels));
    }
    CHECK_FALSE(reader.nextPage().has_value());
    Bytes row;
    CHECK_FALSE(reader.readRow(row));
}

TEST_CASE("A reader can ignore the remaining rows of a page") {
    const std::vector<Page> pages{makePage({500, 700, 150, true}), makePage({9, 9, 72, false})};
    ReplayStream stream(write(pages));
    PageImageReader reader(stream);
    REQUIRE(reader.nextPage().has_value());
    Bytes row(1500), wrong(1499);
    CHECK(reader.readRow(row));
    CHECK_THROWS_AS(reader.readRow(wrong), std::invalid_argument);
    CHECK((read(reader).pixels == pages[1].pixels));
}

TEST_CASE("A white page is small") {
    const PageFormat format{2480, 3508, 300, true};
    const Page page{format, Bytes(format.rowBytes() * 3508, 0xFF)};
    CHECK(write({page}).size() < 400);
}

TEST_CASE("The data is a PWG raster file") {
    const Bytes raster = decompress(write({{{4, 3, 300, true},
                                            {1, 2, 3, 1, 2, 3, 4, 5, 6, 7, 8, 9,      //
                                             1, 2, 3, 1, 2, 3, 4, 5, 6, 7, 8, 9,      //
                                             0, 0, 0, 1, 1, 1, 2, 2, 2, 2, 2, 2}}}));
    REQUIRE(raster.size() > 1800);
    CHECK(std::string(raster.begin(), raster.begin() + 13) == "RaS2PwgRaster");
    const Bytes rows(raster.begin() + 1800, raster.end());
    CHECK(rows == Bytes{1, 1, 1, 2, 3, 255, 4, 5, 6, 7, 8, 9,  //
                        0, 255, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2});
    // Other programs use this code for the white end of a row.
    Bytes white(raster.begin(), raster.begin() + 1800);
    white.insert(white.end(), {2, 0, 1, 2, 3, 128});
    ReplayStream stream(compress(white));
    PageImageReader reader(stream);
    const Page page = read(reader);
    CHECK(Bytes(page.pixels.begin(), page.pixels.begin() + 12) ==
          Bytes{1, 2, 3, 255, 255, 255, 255, 255, 255, 255, 255, 255});
}

TEST_CASE("A plain raster file becomes a print job") {
    const Bytes file = write({makePage({100, 90, 300, true}), makePage({70, 30, 600, false})});
    const Bytes raster = decompress(file);
    Bytes result;
    MemoryFile out(result);
    ReplayStream in(raster);
    CHECK(convertRaster(in, out) == 2);
    CHECK((result == file));

    for (const std::size_t size : {std::size_t{0}, std::size_t{3}, std::size_t{100}, raster.size() - 1}) {
        ReplayStream shorter(Bytes(raster.begin(), raster.begin() + static_cast<std::ptrdiff_t>(size)));
        CHECK_THROWS_AS(convertRaster(shorter, out), Error);
    }
    ReplayStream compressed(file);
    CHECK_THROWS_AS(convertRaster(compressed, out), ProtocolError);
}

TEST_CASE("The writer refuses an incorrect use") {
    Bytes file;
    MemoryFile out(file);
    PageImageWriter writer(out);
    for (const PageFormat& format : {PageFormat{0, 1}, PageFormat{1, -1}, PageFormat{65536, 1}, PageFormat{1, 1, 0},
                                     PageFormat{1, 1, 9601}}) {
        CHECK_THROWS_AS(writer.beginPage(format), std::invalid_argument);
    }
    const Bytes row(6);
    CHECK_THROWS_AS(writer.writeRows(row), std::logic_error);
    writer.beginPage({2, 2});
    CHECK_THROWS_AS(writer.writeRows(std::span(row).first(5)), std::logic_error);
    writer.writeRows(row);
    CHECK_THROWS_AS(writer.beginPage({2, 2}), std::logic_error);
    CHECK_THROWS_AS(writer.finish(), std::logic_error);
    writer.writeRows(row);
    CHECK_THROWS_AS(writer.writeRows(row), std::logic_error);
    writer.finish();
    CHECK_NOTHROW(readAll(file));
}

TEST_CASE("The reader refuses incorrect data") {
    const Bytes good = decompress(write({makePage({40, 30, 300, true})}));
    CHECK_NOTHROW(readAll(compress(good)));
    const auto fails = [&](std::size_t position, std::uint8_t value) {
        CAPTURE(position);
        Bytes bad = good;
        bad[position] = value;
        CHECK_THROWS_AS(readAll(compress(bad)), ProtocolError);
    };
    fails(3, '3');
    // The resolution, the size, the bits, the bytes of a row and the colors.
    for (const std::size_t field : {276U, 280U, 372U, 376U, 384U, 388U, 392U, 400U}) fails(4 + field, 0x80);
    fails(1800, 200);  // More rows than the page has.
    fails(1801, 127);  // A row that is too long.
    fails(1801, 129);
    for (const std::size_t size : {std::size_t{0}, std::size_t{2}, std::size_t{100}, good.size() - 1}) {
        CHECK_THROWS_AS(readAll(compress({good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size)})), Error);
    }
    CHECK_THROWS_AS(readAll(Bytes(100, 1)), ProtocolError);
}

TEST_CASE("A print job can go through a file") {
    const TemporaryDirectory directory("print");
    const Page page = makePage({1000, 800, 150, true});
    const std::string path = directory.file("job.svp");
    {
        const auto out = createDiskStream(path);
        PageImageWriter writer(*out);
        writer.beginPage(page.format);
        writer.writeRows(page.pixels);
        writer.finish();
    }
    const auto in = openDiskStream(path);
    PageImageReader reader(*in);
    CHECK((read(reader).pixels == page.pixels));
    CHECK_FALSE(reader.nextPage().has_value());
}
