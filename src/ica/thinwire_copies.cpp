// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The commands that copy parts of the screen. docs/thinwire.md describes them.
#include <span>

#include "solidvnc/base/error.h"
#include "palette_thinwire.h"

namespace solidvnc::ica {
namespace {

/** Copies areas on the screen, and keeps the area below a menu or a window. */
class CopyCommands final : public CommandGroup {
public:
    bool run(int number, Workspace& work) override {
        switch (number) {
            case 4:
                copy(work);
                return true;
            case 7:
                save(work);
                return true;
            case 8:
                restore(work);
                return true;
            default:
                return false;
        }
    }

private:
    /**
     * Copy an area to a different position.
     * @param work  The shared data.
     */
    void copy(Workspace& work) {
        constexpr int kFlag = 0x800;
        const Pair value = work.reader.pair();
        const Point source{value.first & 0x7FF, value.second & 0x7FF};
        const Brush* brush = nullptr;
        const RasterOp op = value.second & kFlag ? kCopySource : work.readOperation(brush);
        if (value.first & kFlag) {
            const Pair target = work.reader.pair();
            work.canvas.copy(readClipArea(work.reader),
                             {source.x - target.first, source.y - target.second}, op, brush);
            return;
        }
        const ShortPosition at = readShortPosition(work.reader);
        const Size size = size_.read(work.reader, at.sizeFormat);
        const Rect target{at.point.x, at.point.y, size.width, size.height};
        work.canvas.copy(std::span(&target, 1), {source.x - target.x, source.y - target.y}, op,
                         brush);
    }

    /** A handle or a position with more bits in the second byte of a word. */
    struct Packed {
        int value = 0;  ///< The number of 11 or 12 bits.
        int rest = 0;   ///< The word. Its other bits have different functions.
    };

    /**
     * Read a number with its low bits in the second byte of a word.
     * @param work  The shared data.
     * @param mask  The bits of the first byte that are the high bits of the number.
     */
    static Packed readPacked(Workspace& work, int mask) {
        const int word = work.reader.u16();
        return {(word & mask) << 8 | word >> 8, word};
    }

    /**
     * Keep an area of the screen in the cache.
     * @param work  The shared data.
     */
    static void save(Workspace& work) {
        constexpr int kBlock = 2048;
        constexpr int kHeader = 32;
        const Packed first = readPacked(work, 0xF);
        const Packed left = readPacked(work, 7);
        Rect area;
        area.x = left.value;
        area.y = (left.rest & 0x18) << 5 | work.reader.u8();
        area.height = ((first.rest & 0x30) << 4 | work.reader.u8()) + 1;
        area.width = ((left.rest & 0xE0) << 3 | work.reader.u8()) + 1;
        int count = 0;
        if (work.deep()) {
            count = work.reader.u16() + 1;
        } else {
            // The two computers must calculate the same number of blocks.
            const int stride = ((area.x & 7) + area.width + 7) / 2 & ~3;
            count = (area.height * stride + kHeader + kBlock - 1) / kBlock;
        }
        std::vector<int> handles{first.value};
        while (static_cast<int>(handles.size()) < count) {
            const Packed next = readPacked(work, 0xF);
            handles.push_back(next.value);
            // Two handles share three bytes.
            if (static_cast<int>(handles.size()) < count) {
                handles.push_back((next.rest & 0xF0) << 4 | work.reader.u8());
            }
        }
        const Bitmap bitmap = packRaster(work.canvas.grab(area), work.deep() ? 8 : 4);
        // The tag has the size and the position of the area.
        const std::uint64_t tag = bitmap.tag() | static_cast<std::uint64_t>(area.x) << 40 |
                                  static_cast<std::uint64_t>(area.y) << 52;
        work.cache.store(BlockSize::Bytes2048, handles, {tag, bitmap.data});
    }

    /**
     * Draw an area from the cache.
     * @param work  The shared data.
     */
    static void restore(Workspace& work) {
        constexpr int kMoved = 0x80;
        constexpr std::uint64_t kBitmapBits = (std::uint64_t{1} << 40) - 1;
        const Packed handle = readPacked(work, 0xF);
        ObjectCache::Object object = work.cache.load(BlockSize::Bytes2048, handle.value);
        Point position{static_cast<int>(object.tag >> 40 & 0xFFF),
                       static_cast<int>(object.tag >> 52 & 0xFFF)};
        if (handle.rest & kMoved) {
            const Packed left = readPacked(work, 7);
            position = {left.value, (left.rest & 0x18) << 5 | work.reader.u8()};
        }
        const Bitmap bitmap = Bitmap::fromTag(object.tag & kBitmapBits, std::move(object.data));
        const Raster raster = bitmap.raster(sameColors());
        work.canvas.draw({position.x, position.y, bitmap.size.width, bitmap.size.height},
                         kCopySource, nullptr, &raster);
    }

    SizeReader size_;
};

}  // namespace

std::unique_ptr<CommandGroup> makeCopyCommands() { return std::make_unique<CopyCommands>(); }

}  // namespace solidvnc::ica
