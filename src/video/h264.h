// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The parts of the H.264 format that are necessary to control a decoder.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "solidvnc/base/geometry.h"

namespace solidvnc::video {

/** The types of the units in the data. Other types are possible. */
enum class UnitType : std::uint8_t { Slice = 1, KeySlice = 5, Sequence = 7, Picture = 8, Delimiter = 9 };

/** One unit of the data (NAL unit). */
struct Unit {
    UnitType type{};
    std::span<const std::uint8_t> withCode;  ///< The unit with its start code.
    std::span<const std::uint8_t> data;      ///< The unit without its start code.

    /** Tell if the unit has pixels. */
    bool hasPixels() const noexcept { return type == UnitType::Slice || type == UnitType::KeySlice; }
};

/**
 * Find the units.
 * @param data  The data, with start codes.
 */
std::vector<Unit> units(std::span<const std::uint8_t> data);

/**
 * Divide the data into frames.
 * @param data  The data, with start codes.
 * @return The data of each frame, with the units that are necessary for it.
 */
std::vector<std::span<const std::uint8_t>> frames(std::span<const std::uint8_t> data);

/** The factors that change red, green and blue to brightness and two color values. */
enum class ColorMatrix {
    Bt601,  ///< The usual matrix for a height of 576 or less.
    Bt709,  ///< The usual matrix for larger videos.
};

/** The rule for the colors of a video. */
struct ColorRule {
    ColorMatrix matrix = ColorMatrix::Bt601;
    bool fullRange = false;  ///< True for values from 0 to 255, false from 16 to 235.

    bool operator==(const ColorRule&) const = default;
};

/**
 * Get the usual rule for a video that does not tell its rule.
 * @param size  The size of the video.
 */
constexpr ColorRule usualColors(Size size) noexcept {
    return {size.height > 576 ? ColorMatrix::Bt709 : ColorMatrix::Bt601, false};
}

/** The properties of the pictures. */
struct Sequence {
    Size size;
    ColorRule colors;
};

/**
 * Get the properties of the pictures.
 * @param unit  The data of a unit with the type Sequence, without its start code.
 * @return The properties, or nothing if the data is not correct.
 */
std::optional<Sequence> readSequence(std::span<const std::uint8_t> unit);

}  // namespace solidvnc::video
