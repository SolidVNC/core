// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>

#include "byte_script.h"
#include "canvas.h"

namespace solidvnc::test {

/**
 * Makes the drawing commands of the full-color format, and the data of its
 * objects. Each function adds one item.
 */
class ColorScript : public ByteScript<ColorScript> {
public:
    /**
     * Add a number with 7 bits in each byte.
     * @param value  The number.
     */
    ColorScript& variable(std::uint32_t value);

    /**
     * Add the distance to a position, in the shortest format.
     * @param distance  The distance.
     */
    ColorScript& distance(Point distance);

    /**
     * Add a position that is not a distance, in the shortest format.
     * @param position  The position.
     */
    ColorScript& position(Point position);

    /**
     * Add a size.
     * @param size  The size.
     */
    ColorScript& size(Size size) { return position({size.width, size.height}); }

    /**
     * Add a position on the surface as the distance from the last one.
     * @param point  The position.
     */
    ColorScript& at(Point point);

    /**
     * Add a position on the surface and a size.
     * @param area  The area.
     */
    ColorScript& area(const Rect& area);

    /**
     * Add a part of a picture.
     * @param part  The area in the picture.
     */
    ColorScript& part(const Rect& part);

    /**
     * Add a color.
     * @param color  The color.
     */
    ColorScript& color(Pixel color);

    /**
     * Start a screen.
     * @param size  The size.
     * @param bits  The bits for each pixel: 15 or 24.
     */
    ColorScript& screen(Size size, int bits = 24);

    /**
     * Send an object.
     * @param object  The data, which starts with the type.
     * @return The number of the object.
     */
    std::uint16_t object(const ica::Bytes& object);

    /**
     * Use a surface for the next commands.
     * @param number  The number of the surface.
     * @param size    The size, if the surface is new.
     */
    ColorScript& surface(std::uint32_t number, std::optional<Size> size = std::nullopt);

    /**
     * Fill an area with one color.
     * @param target  The area.
     * @param color   The color.
     */
    ColorScript& fill(const Rect& target, Pixel color);

    /**
     * Draw a picture.
     * @param picture  The data of the picture object.
     * @param at       The position.
     */
    ColorScript& picture(const ica::Bytes& picture, Point at);

    /**
     * Draw letters of 8 x 8 pixels. Each new letter becomes an object.
     * @param text   The ASCII text.
     * @param at     The position of the first letter.
     * @param color  The text color.
     */
    ColorScript& text(std::string_view text, Point at, Pixel color);

    /** Get the number of bits for each pixel of the screen. */
    int bits() const { return bits_; }

private:
    int bits_ = 24;
    std::uint16_t next_ = 0;              ///< The number of the next object.
    std::uint32_t surface_ = 0;           ///< The number of the surface.
    std::map<std::uint32_t, Point> last_;  ///< The last position on each surface.
    std::map<char, std::uint16_t> letters_;
};

/** The compression of a picture with full colors. */
enum class ColorCodec : int { Runs = 1, Changes = 2 };

/**
 * Make a picture object with full colors.
 * @param picture  The picture.
 * @param bits     The bits for each pixel: 15 or 24.
 * @param codec    The compression.
 */
ica::Bytes encodePicture(const ica::ColorRaster& picture, int bits, ColorCodec codec);

/**
 * Make a picture object with color numbers.
 * @param picture  The color numbers.
 * @param depth    The bits for each pixel: 1, 4 or 8.
 */
ica::Bytes encodePicture(const ica::Raster& picture, int depth);

/**
 * Use each command of the full-color format one time or more.
 * @param size  The size of the screen. It must be 100 x 60 or larger.
 * @param bits  The bits for each pixel: 15 or 24.
 */
ColorScript drawEachColorCommand(Size size, int bits);

}  // namespace solidvnc::test
