// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The parts of the messages that the two types of RemoteFX share.
#pragma once

#include <vector>

#include "surface_decoder.h"
#include "wavelet.h"

namespace solidvnc::rdp {

/** Stop because a RemoteFX picture is not correct. */
[[noreturn]] void failTile();

/**
 * Read a block.
 * @param in        The blocks.
 * @param contents  Receives the contents of the block.
 * @return The type of the block.
 */
std::uint16_t readBlock(PduReader& in, PduReader& contents);

/**
 * Read one number for each band.
 * @param in     The numbers, with 4 bits each.
 * @param order  The band of each number.
 */
BandNumbers readBandNumbers(PduReader& in, const std::array<std::uint8_t, kBands>& order);

/**
 * Read areas.
 * @param in      The position and the size of each area.
 * @param count   The number of areas.
 * @param limits  The area that the server can change. The positions start at its corner.
 */
std::vector<Rect> readAreas(PduReader& in, int count, const Rect& limits);

/**
 * Draw the parts of a tile that are in some areas.
 * @param pixels   The pixels.
 * @param corner   The position of the tile on the surface.
 * @param areas    The areas. All of them are on the surface.
 * @param surface  The surface.
 * @param damage   Receives the areas that changed.
 */
void drawTile(const TilePixels& pixels, Point corner, const std::vector<Rect>& areas,
              Framebuffer& surface, std::vector<Rect>& damage);

}  // namespace solidvnc::rdp
