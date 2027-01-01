// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The parts that the two types of RemoteFX share. A tile has 64 x 64 pixels and
// three components: the brightness and two colors. A wavelet transform divides
// each component into ten bands (MS-RDPRFX 3.1.8).
#pragma once

#include <array>
#include <cstdint>

#include "../pdu.h"
#include "solidvnc/base/framebuffer.h"

namespace solidvnc::rdp {

inline constexpr int kTileSize = 64;
inline constexpr int kTileValues = kTileSize * kTileSize;
inline constexpr int kBands = 10;

/** The band with the small version of the picture. It is the last one. */
inline constexpr int kSmallBand = kBands - 1;

/** One number for each pixel of a tile, or for each value of its bands. */
using Component = std::array<std::int16_t, kTileValues>;

/** One number for each band. */
using BandNumbers = std::array<std::uint8_t, kBands>;

/** The two ways to divide a tile into bands. */
enum class BandLayout : std::uint8_t {
    Usual,     ///< The two halves have the same size.
    Extended,  ///< The half with the low frequencies is larger.
};

/** The position of a band in a component. */
struct Band {
    int start = 0;
    int count = 0;
};

/**
 * Get the bands, from the smallest details to the small version of the picture.
 * @param layout  The layout.
 */
const std::array<Band, kBands>& bandsOf(BandLayout layout);

/** The two ways to write the values of a component (MS-RDPRFX 3.1.8.1.7). */
enum class RunLengthMode : std::uint8_t { One, Three };

/**
 * Decode the values of a component. If the data is too short, the other values are zero.
 * @param data    The data.
 * @param mode    The type of the data.
 * @param values  Receives the values of the bands.
 */
void decodeRunLengths(ByteView data, RunLengthMode mode, Component& values);

/**
 * Change the differences in the small version of the picture to its values.
 * @param values  The values of the bands.
 * @param layout  The layout of the bands.
 */
void addDifferences(Component& values, BandLayout layout);

/**
 * Make a component from its bands.
 * @param values  The values of the bands. The function replaces them with the pixels.
 * @param layout  The layout of the bands.
 */
void joinBands(Component& values, BandLayout layout);

/** The three components of a tile. */
using TileComponents = std::array<Component, 3>;

/** The pixels of a tile. */
using TilePixels = std::array<Pixel, kTileValues>;

/**
 * Make the pixels from the components.
 * @param components  The brightness, the blue part and the red part.
 * @param pixels      Receives the pixels.
 */
void makePixels(const TileComponents& components, TilePixels& pixels);

}  // namespace solidvnc::rdp
