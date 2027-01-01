// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The commands that draw pictures from the server. docs/thinwire.md describes them.
#include <algorithm>

#include "solidvnc/base/error.h"
#include "palette_thinwire.h"

namespace solidvnc::ica {
namespace {

/** The bits of the word before a picture. */
enum PictureFlag : int {
    kMapFollows = 0x01,  ///< The picture has its own colors.
    kDepth4 = 0x10,      ///< 4 bits for each pixel. For a cached picture: an icon without a size.
    kDepth8 = 0x20,      ///< 8 bits for each pixel. For a cached picture: the small blocks.
    kKeep = 0x40,        ///< Keep the picture in the cache.
    kCached = 0x80,      ///< The picture is in the cache.
};

/** Where the colors of a picture with 4 bits for each pixel come from. */
enum ColorSource : int {
    kStandardColors = 0,  ///< The 16 standard colors.
    kNewColors = 1,       ///< The colors follow.
    kLastColors = 2,      ///< The last colors that came with a picture.
};

/** A picture that is ready to draw, and how to draw it. */
struct Picture {
    Point position;  ///< The screen position of the top left corner.
    RasterOp op = kCopySource;
    const Brush* brush = nullptr;
    Raster raster;
};

/** Draws pictures without a clip area, in a rectangle, or in many rectangles. */
class BitmapCommands final : public CommandGroup {
public:
    bool run(int number, Workspace& work) override {
        constexpr int kDraw = 2;
        constexpr int kDrawInRectangle = 9;
        constexpr int kDrawInArea = 10;
        switch (number) {
            case kDraw: {
                const Picture picture = readPicture(work);
                const Size size = picture.raster.size();
                draw(work, picture, {picture.position.x, picture.position.y, size.width, size.height},
                     {});
                return true;
            }
            case kDrawInRectangle:
                drawInRectangle(work);
                return true;
            case kDrawInArea: {
                const Pair source = work.reader.pair();
                const Picture picture = readPicture(work);
                for (const Rect& area : readClipArea(work.reader)) {
                    draw(work, picture, area,
                         {source.first + area.x - picture.position.x,
                          source.second + area.y - picture.position.y});
                }
                return true;
            }
            default:
                return false;
        }
    }

private:
    /**
     * Draw a part of a picture.
     * @param work     The shared data.
     * @param picture  The picture.
     * @param area     The area of the screen.
     * @param from     The point of the picture for the top left corner of the area.
     */
    static void draw(Workspace& work, const Picture& picture, const Rect& area, Point from) {
        work.canvas.draw(area, picture.op, picture.brush, &picture.raster, from);
    }

    /**
     * Do the command that draws one rectangle of a picture.
     * @param work  The shared data.
     */
    void drawInRectangle(Workspace& work) {
        const Pair value = work.reader.pair();
        const Size clip{(value.first & 0x7FF) + 1, (value.second & 0x3FF) + 1};
        // The number tells how to get the source point. 4 to 6 use the end of the picture.
        const int format = (value.first & 0x800) >> 9 | value.second >> 10;
        Point from;
        if (format == 0) {
            const Pair point = work.reader.pair();
            from = {point.first, point.second};
        } else if (format == 1) {
            from.x = work.reader.u16();
        } else if (format == 2) {
            from.y = work.reader.u16();
        }
        const Picture picture = readPicture(work);
        const Size size = picture.raster.size();
        if (format == 4 || format == 6) from.x = size.width - clip.width;
        if (format == 4 || format == 5) from.y = size.height - clip.height;
        draw(work, picture, {picture.position.x, picture.position.y, clip.width, clip.height},
             from);
    }

    /**
     * Read the position, the operation and the picture.
     * @param work  The shared data.
     */
    Picture readPicture(Workspace& work) {
        constexpr int kHasColors = 0x800;
        constexpr int kHasOperation = 0x400;
        Picture picture;
        const Pair position = work.reader.pair();
        picture.position = {position.first, position.second & 0x3FF};
        ColorMap monoColors{};
        if (position.second & kHasColors) {
            if (work.deep()) {
                monoColors[0] = work.reader.u8();
                monoColors[1] = work.reader.u8();
            } else {
                const int pair = work.reader.u8();
                monoColors[0] = static_cast<std::uint8_t>(pair >> 4);
                monoColors[1] = static_cast<std::uint8_t>(pair & 0xF);
            }
        } else {
            monoColors[1] = work.deep() ? 0xFF : 0xF;
        }
        if (position.second & kHasOperation) picture.op = work.readOperation(picture.brush);

        const int flags = work.reader.u16();
        ColorMap colors = monoColors;
        const Bitmap bitmap = flags & kCached ? loadBitmap(work, flags, colors)
                                              : readBitmap(work, flags, colors);
        picture.raster = bitmap.raster(colors);
        return picture;
    }

    /**
     * Read a picture that is in the cache.
     * @param work    The shared data.
     * @param flags   The word before the picture.
     * @param colors  Receives the color map if the picture is not monochrome.
     */
    Bitmap loadBitmap(Workspace& work, int flags, ColorMap& colors) {
        const int handle = (flags & 0xF) << 8 | flags >> 8;
        const bool small = (flags & kDepth8) != 0;
        ObjectCache::Object object =
            work.cache.load(small ? BlockSize::Bytes512 : BlockSize::Bytes2048, handle);
        Bitmap bitmap = Bitmap::fromTag(object.tag, std::move(object.data));
        if (bitmap.depth == 4) {
            readColorMap(work, work.deep() ? work.reader.u8() >> 6 : kStandardColors, colors);
        } else if (bitmap.depth == 8) {
            readPaletteMap(work, colors);
        }
        return bitmap;
    }

    /**
     * Read a new picture.
     * @param work    The shared data.
     * @param flags   The word before the picture.
     * @param colors  Receives the color map if the picture is not monochrome.
     */
    Bitmap readBitmap(Workspace& work, int flags, ColorMap& colors) {
        Bitmap bitmap;
        WireReader& reader = work.reader;
        if (flags & kDepth8) {
            bitmap.depth = 8;
            bitmap.size.width = ((flags >> 11 & 7) << 8 | reader.u8()) + 1;
            bitmap.size.height = ((flags & 0x700) | reader.u8()) + 1;
            colors = sameColors();
            if (flags & kMapFollows) readPaletteMap(work, colors);
        } else if (flags & kDepth4) {
            bitmap.depth = 4;
            bitmap.skip = flags >> 15;
            bitmap.size.width = ((flags >> 11 & 0xF) << 8 | reader.u8()) + 1;
            bitmap.size.height = ((flags & 0x700) | reader.u8()) + 1;
            readColorMap(work, work.deep() ? flags & 3 : kStandardColors, colors);
        } else {
            bitmap.depth = 1;
            bitmap.skip = flags >> 13;
            bitmap.size.width = ((flags >> 10 & 7) << 8 | reader.u8()) + 1;
            bitmap.size.height = ((flags & 0x300) | reader.u8()) + 1;
        }
        readPixels(work, bitmap, (flags & kKeep) != 0);
        return bitmap;
    }

    /**
     * Read the colors of a picture with 4 bits for each pixel.
     * @param work    The shared data.
     * @param source  A value of ColorSource.
     * @param colors  Receives the map.
     */
    void readColorMap(Workspace& work, int source, ColorMap& colors) {
        if (source == kNewColors) {
            const auto bytes = work.reader.take(16);
            std::copy(bytes.begin(), bytes.end(), lastColors_.begin());
        }
        const bool own = source == kNewColors || source == kLastColors;
        colors = own ? lastColors_ : work.standardMap();
    }

    /**
     * Read the colors of a picture with 8 bits for each pixel.
     * @param work    The shared data.
     * @param colors  Receives the map.
     */
    static void readPaletteMap(Workspace& work, ColorMap& colors) {
        constexpr int kNone = 1;
        constexpr int kDirect = 0;
        constexpr int kLoad = 2;
        colors = sameColors();
        const int code = work.reader.u8();
        if (code == kNone) return;
        const int kind = code >> 6;
        const int handle = kind == kDirect ? 0 : (code & 0xF) << 8 | work.reader.u8();
        ObjectCache::Object object;
        if (kind == kLoad) {
            object = work.cache.load(BlockSize::Bytes512, handle);
        } else {
            const auto bytes = work.reader.take(std::size_t{work.reader.u8()} + 1);
            object.data.assign(bytes.begin(), bytes.end());
            if (kind != kDirect) work.cache.store(BlockSize::Bytes512, handle, object);
        }
        std::copy_n(object.data.begin(), std::min(object.data.size(), colors.size()),
                    colors.begin());
    }

    /**
     * Read the pixels of a picture. They come in sections of full rows.
     * @param work    The shared data.
     * @param bitmap  The picture. It has all of the other data.
     * @param keep    True to keep the picture in the cache.
     */
    static void readPixels(Workspace& work, Bitmap& bitmap, bool keep) {
        constexpr int kRuns = 0x8000;
        constexpr std::size_t kSection = 2048;  // The maximum size in memory.
        constexpr std::size_t kHeader = 8;      // The server adds it to a cached picture.
        const auto rowBytes = static_cast<std::size_t>(bitmap.rowBytes());
        // In the memory of the server, each row fills complete words.
        const std::size_t align = bitmap.depth == 1 ? 2 : 4;
        const std::size_t stride = (rowBytes + align - 1) / align * align;
        const std::size_t length = rowBytes * static_cast<std::size_t>(bitmap.size.height);
        const bool icon = bitmap.depth == 4 && bitmap.skip == 0 &&
                          (bitmap.size == Size{32, 32} || bitmap.size == Size{64, 64});
        const std::size_t header = keep && !icon ? kHeader : 0;
        const bool headerAlone = header != 0 && stride > kSection - kHeader;

        std::vector<int> handles;
        bitmap.data.clear();
        while (bitmap.data.size() < length) {
            const bool first = bitmap.data.empty();
            if (keep) handles.push_back(work.reader.u16());
            if (keep && first && headerAlone) handles.push_back(work.reader.u16());
            const int section = work.reader.u16();
            const int packing = bitmap.depth != 1 && work.deep() ? section >> 12 & 7 : 0;
            const auto raw = work.reader.take(static_cast<std::size_t>(section & 0xFFF));
            std::vector<std::uint8_t> data(raw.begin(), raw.end());
            if (section & kRuns) data = expandRuns(data, 2 * kSection);
            if (packing != 0) {
                const std::size_t room = kSection - (first && !headerAlone ? header : 0);
                const std::size_t rows =
                    std::min(room / stride, (length - bitmap.data.size()) / rowBytes);
                data = unpackPixels(data, packing, bitmap.depth, rows * rowBytes);
            }
            if (data.empty() || data.size() > length - bitmap.data.size()) {
                throw ProtocolError("The server sent a picture with an incorrect length.");
            }
            bitmap.data.insert(bitmap.data.end(), data.begin(), data.end());
        }
        if (!keep) return;
        const std::size_t total = header + stride * static_cast<std::size_t>(bitmap.size.height);
        const bool small = total <= static_cast<std::size_t>(BlockSize::Bytes512);
        work.cache.store(small ? BlockSize::Bytes512 : BlockSize::Bytes2048, handles,
                         {bitmap.tag(), bitmap.data});
    }

    ColorMap lastColors_ = sameColors();  ///< The last colors that came with a picture of 4 bits.
};

}  // namespace

std::unique_ptr<CommandGroup> makeBitmapCommands() { return std::make_unique<BitmapCommands>(); }

}  // namespace solidvnc::ica
