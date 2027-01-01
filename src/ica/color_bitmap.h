// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "canvas.h"
#include "solidvnc/base/error.h"
#include "wire_numbers.h"

namespace solidvnc::ica {

/** Reads the data of one object of the full-color format. */
class ObjectReader : public WireNumbers<ObjectReader> {
public:
    /**
     * Make a reader.
     * @param data  The data of the object.
     */
    explicit ObjectReader(std::span<const std::uint8_t> data) : data_(data) {}

    /**
     * Get bytes.
     * @param count  The number of bytes.
     * @throws ProtocolError  The object is shorter.
     */
    std::span<const std::uint8_t> take(std::size_t count) {
        if (count > data_.size()) throw ProtocolError("A picture object is not complete.");
        const auto part = data_.first(count);
        data_ = data_.subspan(count);
        return part;
    }

    /** Tell if there are no more bytes. */
    bool empty() const noexcept { return data_.empty(); }

private:
    std::span<const std::uint8_t> data_;
};

/** The first byte of an object. It tells the type of the data. */
enum class ObjectType : std::uint8_t {
    Bitmap = 1,
    Glyph = 2,
    Palette = 3,      ///< Red, green and blue for each color.
    PaletteMap = 4,  ///< The number of a screen color for each color.
    Rectangles = 5,
};

/**
 * A picture of the full-color format. A picture with 15 or 24 bits for each
 * pixel has colors. The other pictures have color numbers.
 */
struct ColorBitmap {
    /**
     * Read a picture.
     * @param data  The object, which starts with its type.
     * @return The picture. Its size is 0 if the object has no pixels.
     * @throws ProtocolError  The object is not a picture, or is not correct.
     */
    static ColorBitmap read(std::span<const std::uint8_t> data);

    /** Get the size. */
    Size size() const { return indexes ? indexes->size() : colors.size(); }

    /**
     * Make a picture with colors.
     * @param palette  The color of each color number.
     */
    ColorRaster paint(std::span<const Pixel, 256> palette) &&;

    std::optional<Raster> indexes;  ///< The color numbers.
    ColorRaster colors;             ///< The colors, if there are no color numbers.
};

}  // namespace solidvnc::ica
