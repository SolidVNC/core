// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/thinwire.md describes the commands.
#include "thinwire.h"

#include <algorithm>

#include "solidvnc/base/error.h"

namespace solidvnc::ica {
namespace {

/** The colors of a screen with 16 colors. */
constexpr std::array<Pixel, 16> kStandardColors{
    0x000000, 0x800000, 0x008000, 0x808000, 0x000080, 0x800080, 0x008080, 0x808080,
    0xC0C0C0, 0xFF0000, 0x00FF00, 0xFFFF00, 0x0000FF, 0xFF00FF, 0x00FFFF, 0xFFFFFF};

/**
 * Make the colors of a new screen.
 * @param colors  The number of colors.
 */
std::array<Pixel, 256> initialPalette(int colors) {
    std::array<Pixel, 256> palette{};
    if (colors == 16) {
        std::copy(kStandardColors.begin(), kStandardColors.end(), palette.begin());
        return palette;
    }
    const ColorMap map = standardColors();
    for (std::size_t i = 0; i < kStandardColors.size(); ++i) palette[map[i]] = kStandardColors[i];
    // Windows has four more fixed colors: light green, light blue, cream and gray.
    palette[0x08] = 0xC0DCC0;
    palette[0x09] = 0xA6CAF0;
    palette[0xF6] = 0xFFFBF0;
    palette[0xF7] = 0xA0A0A4;
    return palette;
}

/** Fills areas with a color or a pattern. */
class FillCommands final : public CommandGroup {
public:
    bool run(int number, Workspace& work) override {
        constexpr int kFill = 3;
        constexpr int kFillClipped = 6;
        if (number != kFill && number != kFillClipped) return false;
        const Brush* brush = nullptr;
        const RasterOp op = work.readOperation(brush);
        if (op.usesSource()) throw ProtocolError("The server filled an area without a source.");
        if (number == kFill) {
            const ShortPosition at = readShortPosition(work.reader);
            const Size size = size_.read(work.reader, at.sizeFormat);
            work.canvas.draw({at.point.x, at.point.y, size.width, size.height}, op, brush);
        } else {
            for (const Rect& area : readClipArea(work.reader)) work.canvas.draw(area, op, brush);
        }
        return true;
    }

private:
    SizeReader size_;
};

/** Sets the size, the colors and the mouse pointer. */
class ScreenCommands final : public CommandGroup {
public:
    bool run(int number, Workspace& work) override {
        switch (number) {
            case 1:  // The server starts to draw.
                return true;
            case 5:
                readPointer(work);
                return true;
            case 0x83:
                readScreen(work);
                return true;
            case 0x87:
                readPalette(work);
                return true;
            default:
                return false;
        }
    }

private:
    static constexpr int kSide = 32;                     ///< The size of a pointer.
    static constexpr std::size_t kMaskBytes = kSide * kSide / 8;

    /**
     * Read the size and the number of colors of the screen.
     * @param work  The shared data.
     */
    static void readScreen(Workspace& work) {
        constexpr int kSixteenColors = 1;
        work.reader.take(12);  // Flags and the size of the cache.
        const int modes = work.reader.u16();
        work.reader.take(6);
        const int width = work.reader.u16();
        const Size size{width, work.reader.u16()};
        if (size.area() == 0) throw ProtocolError("The server sent a screen without a size.");
        work.listener.onScreen(size);
        work.colors = modes & kSixteenColors ? 16 : 256;
        work.palette = initialPalette(work.colors);
        work.canvas = Canvas(size, work.colors);
        work.canvas.damageAll();
    }

    /**
     * Read a part of the palette.
     * @param work  The shared data.
     */
    static void readPalette(Workspace& work) {
        enum { kDirect = 0, kStore = 1, kLoad = 2 };
        constexpr std::size_t kLastColor = 255;  // White. It cannot change.
        const int start = work.reader.u16();
        const int kind = start >> 14;
        ObjectCache::Object object;
        int handle = 0;
        BlockSize block = BlockSize::Bytes2048;
        if (kind == kStore || kind == kLoad) {
            const int value = work.reader.u16();
            handle = value >> 4;
            const BlockSize blocks[] = {BlockSize::Bytes128, BlockSize::Bytes512,
                                        BlockSize::Bytes2048, BlockSize::Bytes2048};
            block = blocks[value & 3];
        } else if (kind != kDirect) {
            return;
        }
        const auto first = static_cast<std::size_t>(start & 0xFF);
        if (kind == kLoad) {
            object = work.cache.load(block, handle);
        } else {
            const std::size_t count =
                std::min<std::size_t>(std::size_t{work.reader.u8()} + 1, kLastColor - first);
            const auto bytes = work.reader.take(count * 3);
            object.data.assign(bytes.begin(), bytes.end());
            if (kind == kStore) work.cache.store(block, handle, object);
        }
        const std::size_t count = std::min(object.data.size() / 3, kLastColor - first);
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint8_t* color = object.data.data() + i * 3;
            work.palette[first + i] = Pixel{color[0]} << 16 | Pixel{color[1]} << 8 | color[2];
        }
        work.canvas.damageAll();
    }

    /**
     * Read the 32 x 32 bit masks of a pointer.
     * @param work    The shared data.
     * @param count   The number of masks.
     * @param load    True to get them from the cache.
     * @param store   True to keep them in the cache.
     * @param block   The block size in the cache.
     * @param handle  The handle in the cache.
     */
    static std::vector<std::uint8_t> readMasks(Workspace& work, std::size_t count, bool load,
                                               bool store, BlockSize block, int handle) {
        const std::size_t length = count * kMaskBytes;
        if (load) {
            ObjectCache::Object object = work.cache.load(block, handle);
            if (object.data.size() != length) {
                throw ProtocolError("The server used an object of the cache as a pointer.");
            }
            return std::move(object.data);
        }
        const auto bytes = work.reader.take(length);
        ObjectCache::Object object{0, {bytes.begin(), bytes.end()}};
        if (store) work.cache.store(block, handle, object);
        return std::move(object.data);
    }

    /**
     * Read the colors of a pointer.
     * @param work   The shared data.
     * @param large  True for 8 bits for each pixel, false for 4 bits.
     */
    static Raster readColors(Workspace& work, bool large) {
        constexpr int kLoad = 0x80;
        constexpr int kStore = 0x40;
        const int flags = work.reader.u8();
        const int handle = flags & (kLoad | kStore) ? (flags & 0xF) << 8 | work.reader.u8() : 0;
        const BlockSize block = large ? BlockSize::Bytes2048 : BlockSize::Bytes512;
        Bitmap bitmap{{kSide, kSide}, large ? 8 : 4, 0, {}};
        if (flags & kLoad) {
            ObjectCache::Object object = work.cache.load(block, handle);
            bitmap = Bitmap::fromTag(object.tag, std::move(object.data));
            if (bitmap.size != Size{kSide, kSide}) {
                throw ProtocolError("The server used an object of the cache as a pointer.");
            }
        } else {
            const auto bytes = work.reader.take(static_cast<std::size_t>(bitmap.rowBytes()) * kSide);
            bitmap.data.assign(bytes.begin(), bytes.end());
            if (flags & kStore) work.cache.store(block, handle, {bitmap.tag(), bitmap.data});
        }
        return bitmap.raster(large ? sameColors() : work.standardMap());
    }

    /**
     * Read a pointer shape.
     * @param work  The shared data.
     */
    void readPointer(Workspace& work) {
        constexpr int kHidden = 0x80;
        constexpr int kColor = 0x40;
        constexpr int kHotSpot = 0x20;
        constexpr int kLoad = 0x10;
        constexpr int kStore = 0x08;
        constexpr int kLarge = 0x02;
        const int flags = work.reader.u8();
        if (flags & kHidden) return work.listener.onPointer({});

        const auto slot = static_cast<std::size_t>(flags & 7);
        Point& remembered = flags & kColor ? lastHotSpot_ : hotSpots_[slot];
        Point hotSpot = remembered;
        if (flags & kHotSpot) {
            hotSpot.x = work.reader.u8() & 0x1F;
            hotSpot.y = work.reader.u8() & 0x1F;
        }
        if (flags & (kColor | kStore)) remembered = hotSpot;

        const bool color = (flags & kColor) != 0;
        int handle = static_cast<int>(slot);
        if (color && flags & (kLoad | kStore)) {
            handle = (work.reader.u8() & 0xF) << 8;
            handle |= work.reader.u8();
        }
        // A pointer without colors has a second mask. It selects black or white.
        const std::vector<std::uint8_t> masks =
            readMasks(work, color ? 1 : 2, (flags & kLoad) != 0, (flags & kStore) != 0,
                      color ? BlockSize::Bytes128 : BlockSize::Bytes256, handle);
        const auto bit = [&](std::size_t mask, int x, int y) {
            const std::size_t row = mask * kMaskBytes + static_cast<std::size_t>(y * kSide / 8);
            return (masks[row + static_cast<std::size_t>(x / 8)] >> (7 - x % 8) & 1) != 0;
        };
        const Raster colors = color ? readColors(work, work.deep() && flags & kLarge) : Raster();

        CursorImage pointer{{kSide, kSide}, hotSpot, {}};
        for (int y = 0; y < kSide; ++y) {
            for (int x = 0; x < kSide; ++x) {
                const bool keepsScreen = bit(0, x, y);
                Pixel pixel = 0;
                bool visible = !keepsScreen;
                if (color) {
                    pixel = work.palette[colors.row(y)[x]];
                } else if (bit(1, x, y)) {
                    // With the two bits, Windows inverts the screen. Black is visible on most text.
                    pixel = keepsScreen ? 0 : 0xFFFFFF;
                    visible = true;
                }
                pointer.pixels.push_back(visible ? pixel | 0xFF000000 : 0);
            }
        }
        work.listener.onPointer(pointer);
    }

    Point lastHotSpot_;
    std::array<Point, 8> hotSpots_{};
};

}  // namespace

// --- Brushes ---

const Brush& BrushReader::read(WireReader& reader, int colors, ObjectCache& cache,
                               ObjectCache& letters) {
    constexpr int kFirstObject = 0x10;
    constexpr int kDefine = 0x80;
    constexpr int kLastHighColor = 0x89;
    constexpr int kPaletteColor = 0x8D;
    constexpr int kSame = 0x8E;
    constexpr int kTemporary = 0x8F;
    const int code = reader.u8();
    const bool deep = colors == 256;
    if (code == kSame) return current_;
    if (deep && code >= kDefine && code <= kLastHighColor) {
        current_ = Brush::solid(static_cast<std::uint8_t>(code - kDefine + 246));
    } else if (deep && code == kPaletteColor) {
        current_ = Brush::solid(reader.u8());
    } else if (code == kTemporary) {
        current_ = define(reader, colors, cache, letters, false);
    } else if (code < kFirstObject) {
        current_ = Brush::solid(static_cast<std::uint8_t>(code));
    } else {
        const int index = (code & (kDefine - 1)) - kFirstObject;
        if (index < 0) throw ProtocolError("The server used an unknown brush.");
        Brush& object = objects_[static_cast<std::size_t>(index)];
        if (code >= kDefine) object = define(reader, colors, cache, letters, true);
        current_ = object;
    }
    return current_;
}

Brush BrushReader::define(WireReader& reader, int colors, ObjectCache& cache,
                          ObjectCache& letters, bool keep) {
    constexpr int kNew = 0x80;
    constexpr int kTwoColors = 0x10;
    constexpr int kOrigin = 0x20;
    const int flags = reader.u8();
    const bool deep = colors == 256;
    const bool wide = (flags & 0x50) == 0x40;  // 8 bits for each pixel.
    const bool mono = !wide && flags & kTwoColors;
    int handle = 0;
    if (keep) handle = (flags & (wide ? 0xF : 3)) << 8 | reader.u8();

    ColorMap map = deep && !wide ? standardColors() : sameColors();
    if (mono && deep) {
        map[0] = reader.u8();
        map[1] = reader.u8();
    } else if (mono) {
        const int pair = reader.u8();
        map[0] = static_cast<std::uint8_t>(pair & 0xF);
        map[1] = static_cast<std::uint8_t>(pair >> 4);
    }
    Brush brush;
    if (flags & kOrigin) {
        const int origin = reader.u8();
        brush.origin = {origin & 7, origin >> 3 & 7};
    }

    ObjectCache& store = wide ? cache : letters;
    const BlockSize block = wide ? BlockSize::Bytes128 : BlockSize::Bytes32;
    Bitmap pattern{{8, 8}, wide ? 8 : mono ? 1 : 4, 0, {}};
    const auto length = static_cast<std::size_t>(pattern.rowBytes()) * 8;
    if (!keep || flags & kNew) {
        const auto bytes = reader.take(length);
        pattern.data.assign(bytes.begin(), bytes.end());
        if (keep) store.store(block, handle, {0, pattern.data});
    } else {
        pattern.data = store.load(block, handle).data;
        if (pattern.data.size() != length) {
            throw ProtocolError("The server used an object of the cache as a brush.");
        }
    }
    const Raster raster = pattern.raster(map);
    std::copy_n(raster.row(0), brush.colors.size(), brush.colors.begin());
    if (!deep) {
        for (std::uint8_t& color : brush.colors) color &= 0xF;
    }
    return brush;
}

// --- Workspace ---

const ColorMap& Workspace::standardMap() const {
    static const ColorMap same = sameColors();
    static const ColorMap standard = standardColors();
    return deep() ? standard : same;
}

RasterOp Workspace::readOperation(const Brush*& brush) {
    const RasterOp op(reader.u8());
    brush = op.usesPattern() ? readBrush() : nullptr;
    return op;
}

// --- Decoder ---

std::unique_ptr<CommandGroup> makeFillCommands() { return std::make_unique<FillCommands>(); }

std::unique_ptr<CommandGroup> makeScreenCommands() { return std::make_unique<ScreenCommands>(); }

Thinwire::Thinwire(InputStream& channel, ThinwireListener& listener) : work_(channel, listener) {
    // The most frequent commands are the first ones.
    groups_.push_back(makeTextCommands());
    groups_.push_back(makeFillCommands());
    groups_.push_back(makeBitmapCommands());
    groups_.push_back(makeCopyCommands());
    groups_.push_back(makeLineCommands());
    groups_.push_back(makeScreenCommands());
}

void Thinwire::step() {
    const int number = work_.reader.u8();
    for (const auto& group : groups_) {
        if (group->run(number, work_)) return;
    }
    throw ProtocolError("The server sent an unknown drawing command.");
}

std::vector<Rect> Thinwire::render(Framebuffer& picture) {
    std::vector<Rect> damage = work_.canvas.takeDamage();
    for (const Rect& area : damage) {
        for (int y = area.y; y < area.y + area.height; ++y) {
            const std::uint8_t* in = work_.canvas.row(y) + area.x;
            std::transform(in, in + area.width, picture.row(y) + area.x,
                           [&](std::uint8_t color) { return work_.palette[color]; });
        }
    }
    return damage;
}

}  // namespace solidvnc::ica
