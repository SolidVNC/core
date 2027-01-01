// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <map>
#include <vector>

#include "pdu.h"
#include "solidvnc/base/framebuffer.h"

namespace solidvnc::test {

/** The part of ClearCodec that an encoder uses for a picture. */
enum class ClearMethod {
    Runs,      ///< One list of runs.
    Columns,   ///< Bands with columns from the caches.
    Plain,     ///< Rectangles without compression.
    NsCodec,   ///< Rectangles with NSCodec. They are not exact.
    Palette,   ///< Rectangles with a small number of colors.
};

/** A simple ClearCodec encoder, for the tests. */
class ClearEncoder {
public:
    /**
     * Encode a picture.
     * @param picture  The picture.
     * @param method   The method. For a palette, the picture must have less than 128 colors.
     * @param glyph    The number of the picture in the cache, or -1.
     */
    rdp::Bytes encode(const Framebuffer& picture, ClearMethod method, int glyph = -1);

    /**
     * Use a picture of the cache again.
     * @param glyph  The number of the picture.
     */
    rdp::Bytes useGlyph(int glyph);

private:
    /**
     * Encode a picture as columns.
     * @param picture     The picture.
     * @param background  The color around the text.
     */
    rdp::Bytes encodeColumns(const Framebuffer& picture, Pixel background);

    std::uint8_t sequence_ = 0;
    std::map<std::vector<Pixel>, std::size_t> columns_;  ///< The positions in the cache.
    std::map<std::vector<Pixel>, std::size_t> shortColumns_;
    std::size_t nextColumn_ = 0;
    std::size_t nextShortColumn_ = 0;
};

/**
 * Encode a picture with NSCodec.
 * @param picture   The picture.
 * @param area      The part of the picture.
 * @param lostBits  The number of bits that the color differences lose, and 1.
 * @param halved    True if four pixels share their color differences.
 */
rdp::Bytes encodeNsCodec(const Framebuffer& picture, const Rect& area, int lostBits, bool halved);

/**
 * Encode a picture with the planar method, and with color differences.
 * @param picture   The picture.
 * @param lostBits  The number of bits that the color differences lose, and 1.
 * @param halved    True if four pixels share their color differences.
 */
rdp::Bytes encodePlanar(const Framebuffer& picture, int lostBits, bool halved);

}  // namespace solidvnc::test
