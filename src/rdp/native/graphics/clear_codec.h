// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <span>

#include "nscodec.h"
#include "surface_decoder.h"

namespace solidvnc::rdp {

/**
 * Keeps columns of pixels. A new column replaces the oldest one.
 */
class ColumnCache {
public:
    /** The maximum height of a column. */
    static constexpr int kMaxHeight = 52;

    /**
     * Make an empty cache.
     * @param count  The maximum number of columns.
     */
    explicit ColumnCache(std::size_t count) : heights_(count) {}

    /** Continue with the first column. The cache keeps its contents. */
    void restart() noexcept { next_ = 0; }

    /**
     * Get the memory for a new column.
     * @param height  The height of the column.
     */
    Pixel* add(int height);

    /**
     * Get a column.
     * @param index  The index. It must be less than the maximum number of columns.
     */
    std::span<const Pixel> get(std::size_t index) const noexcept;

private:
    std::vector<std::uint8_t> heights_;
    std::vector<Pixel> pixels_;  ///< It is empty before the first column.
    std::size_t next_ = 0;
};

/**
 * Decodes ClearCodec (MS-RDPEGFX 2.2.4.1), which is exact. Servers use it for
 * text and for the parts of windows. One object decodes all pictures of a
 * connection, because they share the caches.
 */
class ClearCodecDecoder final : public SurfaceDecoder {
public:
    void draw(ByteView data, const Rect& area, Framebuffer& surface,
              std::vector<Rect>& damage) override;

private:
    /** A small picture that the server can use again. */
    struct Glyph {
        Size size;
        std::vector<Pixel> pixels;
    };

    /**
     * Draw the three layers of a picture.
     * @param in       The layers.
     * @param area     The area of the picture.
     * @param surface  The surface.
     */
    void drawLayers(PduReader in, const Rect& area, Framebuffer& surface);

    /**
     * Draw bands, which have text on one background color.
     * @param in       The bands.
     * @param area     The area of the picture.
     * @param surface  The surface.
     */
    void drawBands(PduReader in, const Rect& area, Framebuffer& surface);

    /**
     * Read one column of a band.
     * @param in          The column.
     * @param height      The height of the band.
     * @param background  The background color.
     */
    std::span<const Pixel> readColumn(PduReader& in, int height, Pixel background);

    /**
     * Draw rectangles that each have their own encoding.
     * @param in       The rectangles.
     * @param area     The area of the picture.
     * @param surface  The surface.
     */
    void drawRectangles(PduReader in, const Rect& area, Framebuffer& surface);

    ColumnCache columns_{32768};
    ColumnCache shortColumns_{16384};  ///< Columns without the background above and below.
    std::vector<Glyph> glyphs_{4000};
    NsCodecDecoder nsCodec_;
    std::vector<Pixel> pixels_;
};

}  // namespace solidvnc::rdp
