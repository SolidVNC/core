// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The encodings that replace all pixels of an area and keep no data.
#pragma once

#include "planar.h"
#include "surface_decoder.h"

namespace solidvnc::rdp {

/** Draws pixels without compression. */
class PlainSurfaceDecoder final : public SurfaceDecoder {
public:
    void draw(ByteView data, const Rect& area, Framebuffer& surface,
              std::vector<Rect>& damage) override {
        PduReader in(data);
        for (int y = area.y; y < area.y + area.height; ++y) {
            Pixel* const row = surface.row(y) + area.x;
            for (int x = 0; x < area.width; ++x) row[x] = in.u32() & 0xFFFFFF;
        }
        damage.push_back(area);
    }
};

/** Draws pictures of the planar method. */
class PlanarSurfaceDecoder final : public SurfaceDecoder {
public:
    void draw(ByteView data, const Rect& area, Framebuffer& surface,
              std::vector<Rect>& damage) override {
        decoder_.decode(data, {area.width, area.height}, pixels_);
        damage.push_back(copyPixels(pixels_.data(), area, area, surface));
    }

private:
    PlanarDecoder decoder_;
    std::vector<Pixel> pixels_;
};

}  // namespace solidvnc::rdp
