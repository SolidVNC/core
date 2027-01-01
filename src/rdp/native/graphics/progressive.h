// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <vector>

#include "surface_decoder.h"
#include "wavelet.h"

namespace solidvnc::rdp {

/**
 * Decodes progressive RemoteFX (MS-RDPEGFX 2.2.4.2). The server first sends a
 * tile with a low quality. If it does not change, more data makes it better.
 *
 * Each picture has its own object, because the object keeps the tiles.
 */
class ProgressiveDecoder final : public SurfaceDecoder {
public:
    void draw(ByteView data, const Rect& area, Framebuffer& surface,
              std::vector<Rect>& damage) override;

    /** Get the number of tiles that the object keeps. */
    std::size_t tileCount() const noexcept { return tileCount_; }

private:
    /** The part of a component that the next data needs. */
    struct ComponentState {
        Component values{};                          ///< The values of the bands.
        std::array<std::int8_t, kTileValues> signs{};  ///< -1, 0 or 1 for each value.
        BandNumbers missing{};  ///< The lowest bits of each band that the server did not send.
    };
    /** A tile of the surface. */
    struct Tile {
        std::array<ComponentState, 3> components;
    };
    struct Region;
    struct TileHeader;

    /**
     * Use a region.
     * @param in       The contents of the block.
     * @param surface  The surface.
     * @param damage   Receives the areas that changed.
     */
    void useRegion(PduReader in, Framebuffer& surface, std::vector<Rect>& damage);

    /**
     * Decode a tile that starts again.
     * @param region  The region.
     * @param in      The contents of the block.
     * @param simple  True if the tile has only one quality.
     * @return The position of the tile.
     */
    Point readFirst(const Region& region, PduReader in, bool simple);

    /**
     * Decode more data for a tile.
     * @param region  The region.
     * @param in      The contents of the block.
     * @return The position of the tile.
     */
    Point readUpgrade(const Region& region, PduReader in);

    /**
     * Read the part that all tiles have.
     * @param region  The region.
     * @param in      The contents of the block.
     */
    TileHeader readHeader(const Region& region, PduReader& in);

    /**
     * Get the index of a tile.
     * @param position  The position of the tile.
     */
    std::size_t index(Point position) const noexcept {
        return static_cast<std::size_t>(position.y) * static_cast<std::size_t>(size_.width) +
               static_cast<std::size_t>(position.x);
    }

    Size size_;  ///< The number of tiles in each direction.
    std::vector<std::unique_ptr<Tile>> tiles_;
    std::size_t tileCount_ = 0;
    Component buffer_;
    TileComponents components_;
    TilePixels pixels_;
};

}  // namespace solidvnc::rdp
