// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A simple encoder for the two types of RemoteFX, for the tests.
#pragma once

#include <vector>

#include "bit_writer.h"
#include "graphics/wavelet.h"

namespace solidvnc::test {

/**
 * Write the values of a component.
 * @param values  The values.
 * @param mode    The type of the data.
 */
rdp::Bytes encodeRunLengths(const rdp::Component& values, rdp::RunLengthMode mode);

/**
 * Divide a component into its bands. rdp::joinBands() does the opposite.
 * @param values  The pixels. The function replaces them with the values of the bands.
 * @param layout  The layout of the bands.
 */
void splitBands(rdp::Component& values, rdp::BandLayout layout);

/**
 * Change pixels to components. rdp::makePixels() does the opposite.
 * @param picture   The picture.
 * @param position  The top left corner of the tile. Outside of the picture, the
 *                  function repeats the last pixels.
 */
rdp::TileComponents makeComponents(const Framebuffer& picture, Point position);

/** Writes progressive RemoteFX. */
class ProgressiveEncoder {
public:
    /**
     * Set the format.
     * @param layout  The layout of the bands.
     * @param step    The bits that the data never has, from 1 to 15.
     */
    explicit ProgressiveEncoder(rdp::BandLayout layout = rdp::BandLayout::Extended, int step = 6)
        : layout_(layout), step_(step) {}

    /**
     * Write all tiles of a picture with one quality. The object keeps the tiles.
     * @param picture  The picture.
     * @param missing  The bits that come later. 0 makes simple tiles.
     */
    rdp::Bytes start(const Framebuffer& picture, int missing = 0);

    /**
     * Send a picture as the difference from the one before.
     * @param picture  The picture. It has the same size, and the other one has its full quality.
     * @param missing  The bits that come later.
     */
    rdp::Bytes change(const Framebuffer& picture, int missing = 0);

    /**
     * Write the data that makes the last picture better.
     * @param missing  The bits that come later. It must be less than before.
     */
    rdp::Bytes upgrade(int missing);

private:
    /**
     * Write the first quality of the tiles.
     * @param missing     The bits that come later.
     * @param difference  True if the tiles are a difference.
     */
    rdp::Bytes writeFirst(int missing, bool difference);

    /**
     * Write the blocks around some tiles.
     * @param type     The type of the tiles.
     * @param tiles    The contents of the tiles.
     * @param missing  The bits that come later.
     */
    rdp::Bytes wrap(std::uint16_t type, const std::vector<rdp::Bytes>& tiles, int missing) const;

    rdp::BandLayout layout_;
    int step_;
    int missing_ = 0;
    Size size_;
    std::vector<rdp::TileComponents> tiles_;      ///< The values of the bands.
    std::vector<rdp::TileComponents> reference_;  ///< The values of the decoder at full quality.
};

/**
 * Write a picture with the usual RemoteFX.
 * @param picture  The picture.
 * @param mode     The type of the data.
 * @param step     The bits that the data does not have, from 6 to 15.
 */
rdp::Bytes encodeRemoteFx(const Framebuffer& picture, rdp::RunLengthMode mode, int step = 6);

}  // namespace solidvnc::test
