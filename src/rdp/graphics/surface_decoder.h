// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <vector>

#include "../pdu.h"
#include "solidvnc/base/framebuffer.h"

namespace solidvnc::rdp {

/** Draws the pictures of one encoding. An object can keep data for its next pictures. */
class SurfaceDecoder {
public:
    virtual ~SurfaceDecoder() = default;

    /**
     * Draw a picture.
     * @param data     The data.
     * @param area     The area of the picture. All of it is on the surface.
     * @param surface  The surface.
     * @param damage   Receives the areas that changed.
     * @throws ProtocolError  The data is not correct.
     */
    virtual void draw(ByteView data, const Rect& area, Framebuffer& surface,
                      std::vector<Rect>& damage) = 0;
};

/**
 * Copy the part of a picture that is in an area.
 * @param pixels    The pixels of the picture.
 * @param picture   The position of the picture on the surface.
 * @param area      The area. All of it is on the surface.
 * @param surface   The surface.
 * @return The area that changed.
 */
inline Rect copyPixels(const Pixel* pixels, const Rect& picture, const Rect& area,
                       Framebuffer& surface) {
    const Rect part = picture.intersect(area);
    for (int y = part.y; y < part.y + part.height; ++y) {
        const Pixel* const row = pixels + static_cast<std::ptrdiff_t>(y - picture.y) * picture.width;
        std::copy_n(row + (part.x - picture.x), part.width, surface.row(y) + part.x);
    }
    return part;
}

}  // namespace solidvnc::rdp
