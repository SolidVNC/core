// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "clear_codec.h"

#include <array>
#include <bit>

namespace solidvnc::test {

using namespace rdp;

namespace {

/** The height of a band, and the size of a rectangle. */
constexpr int kBandHeight = 52;
constexpr int kRectangleSize = 40;

/**
 * Write a number with 16 bits.
 * @param out    The destination.
 * @param value  The number.
 */
PduWriter& put(PduWriter& out, int value) { return out.le16(static_cast<std::uint32_t>(value)); }

/**
 * Write a color.
 * @param out    The destination.
 * @param color  The color.
 */
void putColor(PduWriter& out, Pixel color) {
    for (int shift = 0; shift < 24; shift += 8) out.u8(static_cast<std::uint8_t>(color >> shift));
}

/**
 * Write the length of a run.
 * @param out    The destination.
 * @param count  The length.
 */
void putCount(PduWriter& out, std::size_t count) {
    if (count < 0xFF) {
        out.u8(static_cast<std::uint8_t>(count));
    } else if (count < 0xFFFF) {
        out.u8(0xFF).le16(static_cast<std::uint32_t>(count));
    } else {
        out.u8(0xFF).le16(0xFFFF).le32(static_cast<std::uint32_t>(count));
    }
}

/**
 * Get the pixels of an area, one row after the other.
 * @param picture  The picture.
 * @param area     The area.
 */
std::vector<Pixel> pixelsOf(const Framebuffer& picture, const Rect& area) {
    std::vector<Pixel> pixels;
    for (int y = area.y; y < area.y + area.height; ++y) {
        const Pixel* const row = picture.row(y) + area.x;
        pixels.insert(pixels.end(), row, row + area.width);
    }
    return pixels;
}

/**
 * Write runs of colors.
 * @param pixels  The pixels.
 */
PduWriter encodeRuns(const std::vector<Pixel>& pixels) {
    PduWriter out;
    for (std::size_t i = 0; i < pixels.size();) {
        std::size_t end = i;
        while (end < pixels.size() && pixels[end] == pixels[i]) ++end;
        putColor(out, pixels[i]);
        putCount(out, end - i);
        i = end;
    }
    return out;
}

/**
 * Write pixels with a small number of colors.
 * @param pixels  The pixels.
 */
PduWriter encodePalette(const std::vector<Pixel>& pixels) {
    std::vector<Pixel> colors;
    std::vector<std::size_t> indexes;
    for (const Pixel pixel : pixels) {
        const auto place = std::find(colors.begin(), colors.end(), pixel);
        indexes.push_back(static_cast<std::size_t>(place - colors.begin()));
        if (place == colors.end()) colors.push_back(pixel);
    }
    PduWriter out;
    out.u8(static_cast<std::uint8_t>(colors.size()));
    for (const Pixel color : colors) putColor(out, color);
    const int bits = std::max(static_cast<int>(std::bit_width(colors.size() - 1)), 1);
    for (std::size_t i = 0; i < indexes.size();) {
        const std::size_t first = indexes[i];
        std::size_t end = i;
        while (end + 1 < indexes.size() && indexes[end + 1] == first) ++end;
        const std::size_t run = end - i;
        // Find pixels with consecutive color numbers.
        std::size_t more = 0;
        while (end + 1 < indexes.size() && indexes[end + 1] == first + more + 1 &&
               more + 1 < std::size_t{1} << (8 - bits)) {
            ++end;
            ++more;
        }
        out.u8(static_cast<std::uint8_t>(more << bits | (first + more)));
        putCount(out, run);
        i = end + 1;
    }
    return out;
}

/** The brightness and the color differences of a picture. */
using Planes = std::array<Bytes, 3>;

/**
 * Divide a picture into its brightness and its color differences.
 * @param picture   The picture.
 * @param area      The part of the picture.
 * @param lostBits  The number of bits that the color differences lose, and 1.
 * @param halved    True if four pixels share their color differences.
 * @param row       The number of pixels of a row with its padding.
 */
Planes makePlanes(const Framebuffer& picture, const Rect& area, int lostBits, bool halved, int row) {
    Planes planes;
    const int step = halved ? 2 : 1;
    for (int y = 0; y < area.height; ++y) {
        for (int x = 0; x < row; ++x) {
            const Pixel pixel = picture.row(area.y + y)[area.x + std::min(x, area.width - 1)];
            const int red = pixel >> 16 & 0xFF, green = pixel >> 8 & 0xFF, blue = pixel & 0xFF;
            planes[0].push_back(static_cast<std::uint8_t>((red + 2 * green + blue) / 4));
            if (x % step || y % step) continue;
            planes[1].push_back(static_cast<std::uint8_t>((red - blue) / 2 >> (lostBits - 1)));
            planes[2].push_back(
                static_cast<std::uint8_t>((2 * green - red - blue) / 4 >> (lostBits - 1)));
        }
    }
    return planes;
}

/**
 * Compress a plane with the run lengths of NSCodec.
 * @param plane  The plane.
 */
Bytes compressPlane(const Bytes& plane) {
    if (plane.size() < 8) return plane;
    PduWriter out;
    const std::size_t end = plane.size() - 4;
    for (std::size_t i = 0; i < end;) {
        std::size_t next = i;
        while (next < end && plane[next] == plane[i]) ++next;
        const std::size_t count = next - i;
        out.u8(plane[i]);
        if (count > 1) out.u8(plane[i]);
        if (count > 256) {
            out.u8(0xFF).le32(static_cast<std::uint32_t>(count));
        } else if (count > 1) {
            out.u8(static_cast<std::uint8_t>(count - 2));
        }
        i = next;
    }
    out.add(ByteView(plane).last(4));
    return out.size() < plane.size() ? Bytes(out.data().begin(), out.data().end()) : plane;
}

/**
 * Get the most frequent color.
 * @param pixels  The pixels.
 */
Pixel mostFrequent(const std::vector<Pixel>& pixels) {
    std::map<Pixel, int> counts;
    for (const Pixel pixel : pixels) ++counts[pixel];
    return std::max_element(counts.begin(), counts.end(),
                            [](const auto& a, const auto& b) { return a.second < b.second; })
        ->first;
}

}  // namespace

Bytes encodeNsCodec(const Framebuffer& picture, const Rect& area, int lostBits, bool halved) {
    const int row = halved ? (area.width + 7) / 8 * 8 : area.width;
    Planes planes = makePlanes(picture, area, lostBits, halved, row);
    PduWriter out;
    for (Bytes& plane : planes) {
        plane = compressPlane(plane);
        out.le32(static_cast<std::uint32_t>(plane.size()));
    }
    out.le32(0).u8(static_cast<std::uint8_t>(lostBits)).u8(halved).zeros(2);
    for (const Bytes& plane : planes) out.add(plane);
    return {out.data().begin(), out.data().end()};
}

Bytes encodePlanar(const Framebuffer& picture, int lostBits, bool halved) {
    const Size size = picture.size();
    const Planes planes =
        makePlanes(picture, {0, 0, size.width, size.height}, lostBits, halved, size.width);
    PduWriter out;
    out.u8(static_cast<std::uint8_t>(0x20 | (halved ? 8 : 0) | lostBits));
    for (const Bytes& plane : planes) out.add(plane);
    out.u8(0);
    return {out.data().begin(), out.data().end()};
}

Bytes ClearEncoder::encode(const Framebuffer& picture, ClearMethod method, int glyph) {
    const Size size = picture.size();
    const std::vector<Pixel> pixels = pixelsOf(picture, {0, 0, size.width, size.height});
    const Pixel background = mostFrequent(pixels);
    const bool isRuns = method == ClearMethod::Runs;
    const PduWriter runs = encodeRuns(isRuns ? pixels : std::vector(pixels.size(), background));
    PduWriter bands, rectangles;
    if (method == ClearMethod::Columns) bands.add(encodeColumns(picture, background));
    for (int y = 0; y < size.height && !isRuns && method != ClearMethod::Columns;
         y += kRectangleSize) {
        for (int x = 0; x < size.width; x += kRectangleSize) {
            const Rect area{x, y, std::min(kRectangleSize, size.width - x),
                            std::min(kRectangleSize, size.height - y)};
            PduWriter data;
            if (method == ClearMethod::NsCodec) {
                data.add(encodeNsCodec(picture, area, 1 + x / kRectangleSize % 4, y % 80 != 0));
            } else if (method == ClearMethod::Palette) {
                data = encodePalette(pixelsOf(picture, area));
            } else {
                for (const Pixel pixel : pixelsOf(picture, area)) putColor(data, pixel);
            }
            for (const int value : {area.x, area.y, area.width, area.height}) put(rectangles, value);
            rectangles.le32(static_cast<std::uint32_t>(data.size()));
            rectangles.u8(method == ClearMethod::Plain ? 0 : method == ClearMethod::NsCodec ? 1 : 2);
            rectangles.add(data.data());
        }
    }
    PduWriter out;
    out.u8(glyph >= 0 ? 1 : 0).u8(sequence_++);
    if (glyph >= 0) put(out, glyph);
    const PduWriter* const layers[] = {&runs, &bands, &rectangles};
    for (const PduWriter* const layer : layers) {
        out.le32(static_cast<std::uint32_t>(layer->size()));
    }
    for (const PduWriter* const layer : layers) out.add(layer->data());
    return {out.data().begin(), out.data().end()};
}

Bytes ClearEncoder::useGlyph(int glyph) {
    PduWriter out;
    out.u8(3).u8(sequence_++);
    put(out, glyph);
    return {out.data().begin(), out.data().end()};
}

Bytes ClearEncoder::encodeColumns(const Framebuffer& picture, Pixel background) {
    PduWriter out;
    const Size size = picture.size();
    for (int y = 0; y < size.height; y += kBandHeight) {
        const int height = std::min(kBandHeight, size.height - y);
        for (const int value : {0, size.width - 1, y, y + height - 1}) put(out, value);
        putColor(out, background);
        for (int x = 0; x < size.width; ++x) {
            const std::vector<Pixel> column = pixelsOf(picture, {x, y, 1, height});
            if (const auto place = columns_.find(column); place != columns_.end()) {
                put(out, static_cast<int>(0x8000 | place->second));
                continue;
            }
            columns_[column] = nextColumn_++;
            auto first = column.begin();
            auto last = column.end();
            while (first != last && *first == background) ++first;
            while (first != last && *(last - 1) == background) --last;
            const auto top = static_cast<int>(first - column.begin());
            const std::vector<Pixel> middle(first, last);
            if (const auto place = shortColumns_.find(middle); place != shortColumns_.end()) {
                put(out, static_cast<int>(0x4000 | place->second)).u8(static_cast<std::uint8_t>(top));
                continue;
            }
            shortColumns_[middle] = nextShortColumn_++;
            put(out, top | static_cast<int>(last - column.begin()) << 8);
            for (const Pixel pixel : middle) putColor(out, pixel);
        }
    }
    return {out.data().begin(), out.data().end()};
}

}  // namespace solidvnc::test
