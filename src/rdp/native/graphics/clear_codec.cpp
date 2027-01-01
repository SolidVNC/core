// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "clear_codec.h"

#include <array>
#include <bit>

namespace solidvnc::rdp {
namespace {

/** Stop because of data that is not correct. */
[[noreturn]] void fail() {
    throw ProtocolError("A ClearCodec picture of the RDP server is not correct.");
}

/**
 * Read a color.
 * @param in  The color, with 3 bytes.
 */
Pixel readColor(PduReader& in) {
    const ByteView p = in.take(3);
    return Pixel{p[0]} | Pixel{p[1]} << 8 | Pixel{p[2]} << 16;
}

/**
 * Read the length of a run. A larger number has more bytes.
 * @param in  The number.
 */
std::size_t readCount(PduReader& in) {
    const std::uint8_t small = in.u8();
    if (small != 0xFF) return small;
    const std::uint16_t middle = in.u16();
    return middle != 0xFFFF ? middle : in.u32();
}

/** Puts pixels into an area, from the left to the right and from the top to the bottom. */
class AreaWriter {
public:
    /**
     * Start at the top left corner.
     * @param area     The area. All of it is on the surface.
     * @param surface  The surface.
     */
    AreaWriter(const Rect& area, Framebuffer& surface)
        : area_(area), surface_(surface), left_(static_cast<std::size_t>(Size{area.width, area.height}.area())) {}

    /** Get the number of pixels that have no color yet. */
    std::size_t left() const noexcept { return left_; }

    /**
     * Put pixels with the same color.
     * @param color  The color.
     * @param count  The number of pixels.
     */
    void fill(Pixel color, std::size_t count) {
        if (count > left_) fail();
        left_ -= count;
        while (count > 0) {
            const auto part = std::min(count, static_cast<std::size_t>(area_.width - x_));
            std::fill_n(surface_.row(area_.y + y_) + area_.x + x_, part, color);
            count -= part;
            x_ += static_cast<int>(part);
            if (x_ == area_.width) {
                x_ = 0;
                ++y_;
            }
        }
    }

private:
    Rect area_;
    Framebuffer& surface_;
    std::size_t left_;
    int x_ = 0;
    int y_ = 0;
};

/**
 * Draw the first layer, which is a list of runs.
 * @param in       The runs.
 * @param area     The area.
 * @param surface  The surface.
 */
void drawRuns(PduReader in, const Rect& area, Framebuffer& surface) {
    AreaWriter out(area, surface);
    while (in.left() > 0) {
        const Pixel color = readColor(in);
        out.fill(color, readCount(in));
    }
    if (out.left() > 0) fail();
}

/**
 * Draw a rectangle that has a small number of colors (MS-RDPEGFX 2.2.4.1.1.3.1.3).
 * @param in       The colors and the runs.
 * @param area     The area.
 * @param surface  The surface.
 */
void drawPalette(PduReader in, const Rect& area, Framebuffer& surface) {
    constexpr std::size_t kMaxColors = 127;
    std::array<Pixel, kMaxColors> colors;
    const std::size_t count = in.u8();
    if (count == 0 || count > kMaxColors) fail();
    for (std::size_t i = 0; i < count; ++i) colors[i] = readColor(in);
    const int indexBits = std::max(static_cast<int>(std::bit_width(count - 1)), 1);
    AreaWriter out(area, surface);
    while (out.left() > 0) {
        // A run of one color, and then one pixel of each color up to the last one.
        const unsigned value = in.u8();
        const std::size_t last = value & ((1U << indexBits) - 1);
        const std::size_t more = value >> indexBits;
        if (last >= count || more > last) fail();
        out.fill(colors[last - more], readCount(in));
        for (std::size_t i = last - more; i <= last; ++i) out.fill(colors[i], 1);
    }
}

/**
 * Draw a rectangle without compression.
 * @param in       The colors.
 * @param area     The area.
 * @param surface  The surface.
 */
void drawPlain(PduReader in, const Rect& area, Framebuffer& surface) {
    for (int y = area.y; y < area.y + area.height; ++y) {
        Pixel* const row = surface.row(y) + area.x;
        for (int x = 0; x < area.width; ++x) row[x] = readColor(in);
    }
}

}  // namespace

Pixel* ColumnCache::add(int height) {
    if (pixels_.empty()) pixels_.resize(heights_.size() * kMaxHeight);
    const std::size_t index = next_;
    next_ = (next_ + 1) % heights_.size();
    heights_[index] = static_cast<std::uint8_t>(height);
    return pixels_.data() + index * kMaxHeight;
}

std::span<const Pixel> ColumnCache::get(std::size_t index) const noexcept {
    return {pixels_.data() + (pixels_.empty() ? 0 : index * kMaxHeight), heights_[index]};
}

void ClearCodecDecoder::draw(ByteView data, const Rect& area, Framebuffer& surface,
                             std::vector<Rect>& damage) {
    constexpr int kGlyph = 1;
    constexpr int kUseGlyph = 2;
    constexpr int kRestart = 4;
    constexpr std::uint64_t kMaxGlyph = 1024;
    PduReader in(data);
    const std::uint8_t flags = in.u8();
    in.skip(1);  // The sequence number.
    if (flags & kRestart) {
        columns_.restart();
        shortColumns_.restart();
    }
    const Size size{area.width, area.height};
    Glyph* glyph = nullptr;
    if (flags & kGlyph) {
        const std::uint16_t index = in.u16();
        if (index >= glyphs_.size() || size.area() > kMaxGlyph) fail();
        glyph = &glyphs_[index];
    }
    damage.push_back(area);
    if (flags & kUseGlyph) {
        if (!glyph || glyph->size != size) fail();
        copyPixels(glyph->pixels.data(), area, area, surface);
        return;
    }
    if (in.left() > 0) drawLayers(in, area, surface);
    if (!glyph) return;
    glyph->size = size;
    glyph->pixels.clear();
    for (int y = area.y; y < area.y + area.height; ++y) {
        const Pixel* const row = surface.row(y) + area.x;
        glyph->pixels.insert(glyph->pixels.end(), row, row + area.width);
    }
}

void ClearCodecDecoder::drawLayers(PduReader in, const Rect& area, Framebuffer& surface) {
    const std::size_t runs = in.u32();
    const std::size_t bands = in.u32();
    const std::size_t rectangles = in.u32();
    if (runs > 0) drawRuns(in.part(runs), area, surface);
    drawBands(in.part(bands), area, surface);
    drawRectangles(in.part(rectangles), area, surface);
}

void ClearCodecDecoder::drawBands(PduReader in, const Rect& area, Framebuffer& surface) {
    while (in.left() > 0) {
        const int left = in.u16();
        const int right = in.u16();
        const int top = in.u16();
        const int bottom = in.u16();
        const Pixel background = readColor(in);
        const Rect band{left, top, right - left + 1, bottom - top + 1};
        if (band.empty() || !band.fitsIn({area.width, area.height})) fail();
        if (band.height > ColumnCache::kMaxHeight) fail();
        for (int x = 0; x < band.width; ++x) {
            const auto column = readColumn(in, band.height, background);
            const int height = std::min(static_cast<int>(column.size()), band.height);
            for (int y = 0; y < height; ++y) {
                surface.row(area.y + band.y + y)[area.x + band.x + x] =
                    column[static_cast<std::size_t>(y)];
            }
        }
    }
}

std::span<const Pixel> ClearCodecDecoder::readColumn(PduReader& in, int height, Pixel background) {
    constexpr int kFromCache = 0x8000;
    constexpr int kFromShortCache = 0x4000;
    const std::uint16_t header = in.u16();
    if (header & kFromCache) return columns_.get(header & 0x7FFF);
    std::span<const Pixel> middle;
    int top = 0;
    if (header & kFromShortCache) {
        middle = shortColumns_.get(header & 0x3FFF);
        top = in.u8();
    } else {
        top = header & 0xFF;
        const int count = (header >> 8) - top;
        if (count < 0 || count > ColumnCache::kMaxHeight) fail();
        Pixel* const pixels = shortColumns_.add(count);
        for (int i = 0; i < count; ++i) pixels[i] = readColor(in);
        middle = {pixels, static_cast<std::size_t>(count)};
    }
    if (top > height) fail();
    Pixel* const column = columns_.add(height);
    std::fill_n(column, height, background);
    std::copy_n(middle.begin(), std::min<std::size_t>(middle.size(), static_cast<std::size_t>(height - top)),
                column + top);
    return {column, static_cast<std::size_t>(height)};
}

void ClearCodecDecoder::drawRectangles(PduReader in, const Rect& area, Framebuffer& surface) {
    while (in.left() > 0) {
        Rect part;
        for (int* const value : {&part.x, &part.y, &part.width, &part.height}) *value = in.u16();
        const std::size_t length = in.u32();
        const std::uint8_t encoding = in.u8();
        const PduReader data = in.part(length);
        if (!part.fitsIn({area.width, area.height})) fail();
        if (part.empty()) continue;
        part.x += area.x;
        part.y += area.y;
        switch (encoding) {
            case 0: drawPlain(data, part, surface); break;
            case 1:
                copyPixels(nsCodec_.decode(data.rest(), {part.width, part.height}).data(), part, part,
                           surface);
                break;
            case 2: drawPalette(data, part, surface); break;
            default: fail();
        }
    }
}

}  // namespace solidvnc::rdp
