// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <chrono>
#include <map>
#include <optional>
#include <vector>

#include "canvas.h"
#include "color_bitmap.h"
#include "object_ring.h"
#include "thinwire.h"

namespace solidvnc::ica {

/** The command that starts a screen of the full-color format. */
constexpr int kColorScreen = 0x90;

/**
 * The second generation of the picture format. Its screens have 15 or 24
 * bits for each pixel. MetaFrame XP and all later servers use it.
 */
class ColorThinwire final : public PictureDecoder {
public:
    /**
     * Make a decoder.
     * @param reader    The data of the picture channel.
     * @param listener  Receives the events.
     */
    ColorThinwire(WireReader& reader, ThinwireListener& listener);

    void run(int number) override;
    bool damaged() const noexcept override { return surfaces_.at(kScreen).canvas.damaged(); }
    std::vector<Rect> render(Framebuffer& picture) override;

private:
    using Clock = std::chrono::steady_clock;

    /** An area that the server draws on: the screen, or a hidden picture. */
    struct Surface {
        ColorCanvas canvas;
        std::vector<Rect> clip;  ///< The areas that can change. An empty list is no limit.
        ColorBrush brush;
        Pixel fillColor = 0;
        Pixel textColor = 0;
        Pixel textBackground = 0;
        Pixel lineColor = 0;
        RasterOp lineOperation = kCopyPattern;
        bool opaqueText = false;
        Point position;  ///< The last position. The next one is a distance from it.
    };

    /** An area of the screen that the server can show again. */
    struct SavedArea {
        Point corner;
        ColorRaster pixels;
    };

    /** The numbers of the objects that have a picture. */
    struct PictureObject {
        std::optional<std::uint16_t> palette;  ///< The object with the colors.
        std::uint16_t pixels = 0;
    };

    /** Read the size, the colors and the memory of the screen. */
    void readScreen();

    /** Read the shape of the mouse pointer. */
    void readPointer();

    /** Read a clip area with more than one rectangle. */
    void readClipArea();

    /** Read the pattern for the fill operations. */
    void readPatternBrush();

    /** Read new colors for the palette. */
    void readPalette();

    /** Copy an area of the surface to a different position. */
    void copyArea();

    /**
     * Draw a picture as it is. The server makes sure that the clip area has no effect.
     * @param partial  True if the command has a part of the picture.
     */
    void showPicture(bool partial);

    /** Draw a picture with a raster operation, or do an operation without a picture. */
    void drawPicture();

    /** Draw a line of text. */
    void drawText();

    /** Draw lines. */
    void drawPath();

    /**
     * Draw lines that only go in the eight main directions.
     * @param path      The data of the lines.
     * @param position  The start point.
     */
    void drawSteps(ObjectReader& path, Point position);

    /**
     * Draw a line in the visible parts of the surface.
     * @param from  The first pixel.
     * @param to    The end. This pixel is not a part of the line.
     */
    void drawLine(Point from, Point to);

    /** Keep an area of the surface. */
    void saveArea();

    /** Show an area that the server kept. */
    void restoreArea();

    /** Make a hidden surface and draw on it. */
    void createSurface();

    /** Remove a hidden surface. */
    void deleteSurface();

    /**
     * Use a different surface.
     * @param number  The number of the surface.
     */
    void selectSurface(std::uint32_t number);

    /** Tell the server how much time passed from a mark in the data. */
    void answerStopwatch();

    /** Read a color. */
    Pixel readColor();

    /** Read a position, which is a distance from the last position. */
    Point readPosition();

    /** Read a rectangle. Its position is a distance from the last position. */
    Rect readArea();

    /** Read a rectangle with a position that is not a distance. */
    Rect readPart();

    /**
     * Read the numbers of the objects with a picture.
     * @param flags  The flags of the command.
     */
    PictureObject readPictureObject(int flags);

    /**
     * Get a picture from the memory.
     * @param object  The numbers of the objects.
     */
    ColorRaster loadPicture(const PictureObject& object) const;

    /**
     * Get a palette from the memory.
     * @param object  The number of the object.
     */
    std::array<Pixel, 256> loadPalette(std::uint32_t object) const;

    /**
     * Get an object, and make sure that it has the correct type.
     * @param object  The number of the object.
     * @param type    The type.
     * @return A reader for the data after the type.
     */
    ObjectReader loadObject(std::uint32_t object, ObjectType type) const;

    /**
     * Do a drawing function for each visible part of an area.
     * @param area  The area.
     * @param draw  The function. Its parameter is the part.
     */
    template <class Draw>
    void forEachPart(const Rect& area, Draw draw) const;

    /**
     * Fill the visible parts of an area with one color.
     * @param area   The area.
     * @param color  The color.
     */
    void fill(const Rect& area, Pixel color);

    /**
     * Make sure that there is sufficient memory for a new hidden picture.
     * @param size  The size of the picture.
     * @throws LimitError  All of the hidden pictures together are too large.
     */
    void checkHiddenPixels(Size size) const;

    static constexpr std::uint32_t kScreen = 0;

    WireReader& reader_;
    ThinwireListener& listener_;
    bool trueColor_ = true;  ///< True for 24 bits for each pixel, false for 15 bits.
    std::array<Pixel, 256> palette_{};
    CursorImage pointer_;  ///< The last pointer that was not hidden.
    ObjectRing objects_;
    std::map<std::uint32_t, Surface> surfaces_;
    Surface* surface_;  ///< The surface for the drawing commands.
    std::map<std::uint8_t, SavedArea> saved_;
    std::map<std::uint16_t, Clock::time_point> stopwatches_;
};

}  // namespace solidvnc::ica
