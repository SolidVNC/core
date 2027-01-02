// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include "surface_decoder.h"
#include "wavelet.h"

namespace solidvnc::rdp {

/**
 * Decodes RemoteFX (MS-RDPRFX). Servers use it for a client that must not keep
 * the tiles.
 */
class RemoteFxDecoder final : public SurfaceDecoder {
public:
    void draw(ByteView data, const Rect& area, Framebuffer& surface,
              std::vector<Rect>& damage) override;

private:
    /**
     * Use a list of tiles.
     * @param in       The contents of the block.
     * @param origin   The position of the picture on the surface.
     * @param areas    The areas that the server changed.
     * @param surface  The surface.
     * @param damage   Receives the areas that changed.
     */
    void useTiles(PduReader in, Point origin, const std::vector<Rect>& areas, Framebuffer& surface,
                  std::vector<Rect>& damage);

    TileComponents components_;
    TilePixels pixels_;
};

}  // namespace solidvnc::rdp
