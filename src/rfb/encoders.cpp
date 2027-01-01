// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "encoder.h"

#include <algorithm>
#include <array>
#include <vector>

#include "deflate_writer.h"
#include "differences.h"
#include "palette.h"
#include "solidvnc/rfb/encodings.h"
#include "zstd_codec.h"

namespace solidvnc::rfb {
namespace {

/**
 * Do a function for each tile of a block, in the sequence of the RFC.
 * @param block   The block.
 * @param size    The width and the height of a tile.
 * @param action  The function. Its parameter is the tile in the block.
 */
template <class Action>
void forEachTile(const PixelBlock& block, int size, Action action) {
    for (int y = 0; y < block.height; y += size) {
        for (int x = 0; x < block.width; x += size) {
            action(Rect{x, y, std::min(size, block.width - x), std::min(size, block.height - y)});
        }
    }
}

/**
 * Do a function for each run of pixels with the same color.
 * A run can continue on the subsequent rows.
 * @param block   The block.
 * @param tile    The part of the block.
 * @param action  The function. Its parameters are the color and the length.
 */
template <class Action>
void forEachRun(const PixelBlock& block, const Rect& tile, Action action) {
    std::uint32_t color = block.row(tile.x, tile.y, 1)[0];
    int length = 0;
    for (int y = 0; y < tile.height; ++y) {
        for (const std::uint32_t pixel : block.row(tile.x, tile.y + y, tile.width)) {
            if (pixel != color) {
                action(color, length);
                color = pixel;
                length = 0;
            }
            ++length;
        }
    }
    action(color, length);
}

/**
 * Write palette indexes with 1, 2 or 4 bits for each pixel. Each row starts
 * with a new byte.
 * @param block  The block.
 * @param tile   The part of the block.
 * @param bits   The number of bits.
 * @param index  A function that gives the index of a color.
 * @param out    The destination.
 */
template <class Index>
void putPacked(const PixelBlock& block, const Rect& tile, int bits, Index index,
               ByteWriter& out) {
    const auto rowBytes = static_cast<std::size_t>((tile.width * bits + 7) / 8);
    std::uint8_t* p = out.extend(rowBytes * static_cast<std::size_t>(tile.height));
    for (int y = 0; y < tile.height; ++y) {
        int shift = 8;
        unsigned value = 0;
        for (const std::uint32_t pixel : block.row(tile.x, tile.y + y, tile.width)) {
            shift -= bits;
            value |= static_cast<unsigned>(index(pixel)) << shift;
            if (shift == 0) {
                *p++ = static_cast<std::uint8_t>(value);
                shift = 8;
                value = 0;
            }
        }
        if (shift != 8) *p++ = static_cast<std::uint8_t>(value);
    }
}

/**
 * Write the pixels of a tile without compression.
 * @param block  The block.
 * @param tile   The part of the block.
 * @param bytes  The bytes of a pixel.
 * @param out    The destination.
 */
void putRaw(const PixelBlock& block, const Rect& tile, const PixelBytes& bytes, ByteWriter& out) {
    for (int y = 0; y < tile.height; ++y) {
        bytes.put(out, block.row(tile.x, tile.y + y, tile.width));
    }
}

/**
 * Supplies the encoding number and the largest rectangle.
 * @tparam Number  The encoding number.
 * @tparam Width   The largest width.
 * @tparam Height  The largest height.
 */
template <std::int32_t Number, int Width, int Height>
class EncoderFor : public Encoder {
public:
    std::int32_t encoding() const noexcept final { return Number; }
    Size maxBlock() const noexcept final { return {Width, Height}; }
};

/** Raw: all of the pixels. */
class RawEncoder final : public EncoderFor<encoding::kRaw, 1024, 64> {
public:
    void encode(const PixelBlock& block, const PixelFormat& format, const Compression&,
                ByteWriter& out) override {
        format.full().put(out, block.pixels);
    }
};

/** Hextile: tiles of 16 x 16 pixels, each with a background and rectangles. */
class HextileEncoder final : public EncoderFor<encoding::kHextile, 1024, 64> {
public:
    void encode(const PixelBlock& block, const PixelFormat& format, const Compression&,
                ByteWriter& out) override {
        const PixelBytes& bytes = format.full();
        forEachTile(block, kTile, [&](const Rect& tile) { putTile(block, tile, bytes, out); });
    }

private:
    static constexpr int kTile = 16;
    static constexpr std::uint8_t kRawTile = 1;
    static constexpr std::uint8_t kBackground = 2;
    static constexpr std::uint8_t kForeground = 4;
    static constexpr std::uint8_t kSubrects = 8;
    static constexpr std::uint8_t kSubrectColors = 16;

    /**
     * Write one tile.
     * @param block  The block.
     * @param tile   The tile.
     * @param bytes  The bytes of a pixel.
     * @param out    The destination.
     */
    void putTile(const PixelBlock& block, const Rect& tile, const PixelBytes& bytes,
                 ByteWriter& out) {
        for (int y = 0; y < tile.height; ++y) {
            const auto row = block.row(tile.x, tile.y + y, tile.width);
            std::copy(row.begin(), row.end(), pixels_.begin() + y * kTile);
        }
        const std::uint32_t background = findBackground(tile);
        const auto other = [&](std::uint32_t color) { return color != background; };
        std::uint32_t foreground = background;
        bool manyColors = false;
        for (int y = 0; y < tile.height; ++y) {
            for (int x = 0; x < tile.width; ++x) {
                const std::uint32_t color = pixels_[index(x, y)];
                if (!other(color) || color == foreground) continue;
                manyColors = manyColors || other(foreground);
                foreground = color;
            }
        }

        // Each tile gives all of its colors. Thus the tiles do not depend on
        // the tiles before them, and a Raw tile makes no problem.
        const std::size_t start = out.size();
        const bool oneColor = !other(foreground);
        out.u8(static_cast<std::uint8_t>(
            kBackground | (oneColor ? 0 : kSubrects | (manyColors ? kSubrectColors : kForeground))));
        bytes.put(out, background);
        if (oneColor) return;
        if (!manyColors) bytes.put(out, foreground);

        const std::size_t countAt = out.size();
        out.u8(0);
        const std::size_t limit =
            start + 1 + static_cast<std::size_t>(tile.width * tile.height * bytes.count);
        int count = 0;
        for (int y = 0; y < tile.height; ++y) {
            for (int x = 0; x < tile.width; ++x) {
                const std::uint32_t color = pixels_[index(x, y)];
                if (!other(color)) continue;
                const Size part = takeRectangle(tile, x, y, background);
                if (manyColors) bytes.put(out, color);
                out.u8(static_cast<std::uint8_t>(x << 4 | y));
                out.u8(static_cast<std::uint8_t>((part.width - 1) << 4 | (part.height - 1)));
                if (++count > 255 || out.size() >= limit) {
                    out.truncate(start);
                    out.u8(kRawTile);
                    return putRaw(block, tile, bytes, out);
                }
            }
        }
        out.setU8(countAt, static_cast<std::uint8_t>(count));
    }

    /**
     * Get the position of a pixel in the copy of the tile.
     * @param x  The column.
     * @param y  The row.
     */
    static std::size_t index(int x, int y) { return static_cast<std::size_t>(y * kTile + x); }

    /**
     * Get the color that occurs most among the first two colors.
     * @param tile  The tile. Only its size is important.
     */
    std::uint32_t findBackground(const Rect& tile) const {
        const std::uint32_t first = pixels_[0];
        std::uint32_t second = first;
        int balance = 0;
        for (int y = 0; y < tile.height; ++y) {
            for (int x = 0; x < tile.width; ++x) {
                const std::uint32_t color = pixels_[index(x, y)];
                if (color == first) {
                    ++balance;
                } else {
                    if (second == first) second = color;
                    if (color == second) --balance;
                }
            }
        }
        return balance >= 0 ? first : second;
    }

    /**
     * Find the largest rectangle of one color that starts at a pixel, and
     * replace it with the background.
     * @param tile        The tile. Only its size is important.
     * @param left        The first column.
     * @param top         The first row.
     * @param background  The background color.
     * @return The size of the rectangle.
     */
    Size takeRectangle(const Rect& tile, int left, int top, std::uint32_t background) {
        const std::uint32_t color = pixels_[index(left, top)];
        int right = left + 1;
        while (right < tile.width && pixels_[index(right, top)] == color) ++right;
        int bottom = top + 1;
        const auto sameRow = [&](int y) {
            for (int x = left; x < right; ++x) {
                if (pixels_[index(x, y)] != color) return false;
            }
            return true;
        };
        while (bottom < tile.height && sameRow(bottom)) ++bottom;
        for (int y = top; y < bottom; ++y) {
            std::fill(pixels_.begin() + y * kTile + left, pixels_.begin() + y * kTile + right,
                      background);
        }
        return {right - left, bottom - top};
    }

    std::array<std::uint32_t, kTile * kTile> pixels_;  ///< A copy of the tile.
};

/**
 * Writes tiles of 64 x 64 pixels with palettes and runs.
 * @tparam Number  The encoding number.
 */
template <std::int32_t Number>
class TileEncoder : public EncoderFor<Number, 1024, 64> {
protected:
    /**
     * Write all of the tiles of a block to tiles_.
     * @param block  The block.
     * @param bytes  The bytes of a pixel.
     */
    void putTiles(const PixelBlock& block, const PixelBytes& bytes) {
        tiles_.clear();
        forEachTile(block, 64, [&](const Rect& tile) { putTile(block, tile, bytes); });
    }

    /**
     * Write a tile that has too many colors for a palette, in a special form.
     * @param block  The block.
     * @param tile   The tile.
     * @param bytes  The bytes of a pixel.
     * @return False if there is no special form.
     */
    virtual bool putManyColors(const PixelBlock&, const Rect&, const PixelBytes&) { return false; }

    /**
     * Write the length of the compressed data, and then the data.
     * @param compress  A function that compresses to its parameter.
     * @param out       The destination.
     */
    template <class Compress>
    void putCompressed(Compress compress, ByteWriter& out) {
        compressed_.clear();
        compress(compressed_);
        out.u32(static_cast<std::uint32_t>(compressed_.size())).bytes(compressed_.data());
    }

    ByteWriter tiles_;

private:
    static constexpr int kMaxPalette = 127;

    /**
     * Write one tile in its smallest form.
     * @param block  The block.
     * @param tile   The tile.
     * @param bytes  The bytes of a pixel.
     */
    void putTile(const PixelBlock& block, const Rect& tile, const PixelBytes& bytes) {
        palette_.clear();
        int runs = 0;
        int longRuns = 0;
        forEachRun(block, tile, [&](std::uint32_t color, int length) {
            ++runs;
            if (length > 1) ++longRuns;
            if (palette_.size() <= kMaxPalette) palette_.add(color);
        });
        const int colors = palette_.size();
        if (colors == 1) {
            tiles_.u8(1);
            return bytes.put(tiles_, palette_.colors()[0]);
        }
        if (colors > kMaxPalette && putManyColors(block, tile, bytes)) return;
        // The sizes before the compression. Runs of more than 255 pixels are not important.
        const int pixels = tile.width * tile.height;
        const int raw = pixels * bytes.count;
        const int plainRuns = runs * (bytes.count + 1);
        const bool hasPalette = colors <= kMaxPalette;
        const int none = raw + 1;
        const int paletteRuns = hasPalette ? colors * bytes.count + runs + longRuns : none;
        const int bits = colors == 2 ? 1 : colors <= 4 ? 2 : 4;
        const int packed =
            colors <= 16 ? colors * bytes.count + (tile.width * bits + 7) / 8 * tile.height : none;

        const int best = std::min({raw, plainRuns, paletteRuns, packed});
        if (best == packed) {
            tiles_.u8(static_cast<std::uint8_t>(colors));
            bytes.put(tiles_, palette_.colors());
            putPacked(block, tile, bits, [this](std::uint32_t color) { return palette_.add(color); },
                      tiles_);
        } else if (best == paletteRuns) {
            tiles_.u8(static_cast<std::uint8_t>(128 + colors));
            bytes.put(tiles_, palette_.colors());
            forEachRun(block, tile, [&](std::uint32_t color, int length) {
                const int index = palette_.add(color);
                tiles_.u8(static_cast<std::uint8_t>(length == 1 ? index : index | 128));
                if (length > 1) putLength(length);
            });
        } else if (best == plainRuns) {
            tiles_.u8(128);
            forEachRun(block, tile, [&](std::uint32_t color, int length) {
                bytes.put(tiles_, color);
                putLength(length);
            });
        } else {
            tiles_.u8(0);
            putRaw(block, tile, bytes, tiles_);
        }
    }

    /**
     * Write the length of a run. Each byte of 255 adds to the byte after it.
     * @param length  The length.
     */
    void putLength(int length) {
        for (--length; length >= 255; length -= 255) tiles_.u8(255);
        tiles_.u8(static_cast<std::uint8_t>(length));
    }

    Palette palette_;
    ByteWriter compressed_;
};

/** ZRLE: the tiles, that zlib compresses. */
class ZrleEncoder final : public TileEncoder<encoding::kZrle> {
public:
    void encode(const PixelBlock& block, const PixelFormat& format, const Compression& compression,
                ByteWriter& out) override {
        putTiles(block, format.compact());
        putCompressed([&](ByteWriter& data) {
            zlib_.compress(tiles_.data(), compression.level, data);
        }, out);
    }

private:
    DeflateWriter zlib_;
};

/**
 * Zstd: the tiles, that zstd compresses. Tiles with many colors have differences.
 * These use a zstd stream of their own, because they need a different level.
 */
class ZstdEncoder final : public TileEncoder<encoding::kZstd> {
public:
    void encode(const PixelBlock& block, const PixelFormat& format, const Compression& compression,
                ByteWriter& out) override {
        differences_.clear();
        putTiles(block, format.compact());
        putCompressed([&](ByteWriter& data) {
            // Level 2 of the client has the speed of level 3 of zstd.
            tileStream_.compress(tiles_.data(), std::min(compression.level + 1, kMaxLevel),
                                 compression.windowLog, data);
        }, out);
        if (differences_.size() == 0) return;
        putCompressed([&](ByteWriter& data) {
            differenceStream_.compress(differences_.data(), kDifferenceLevel,
                                       compression.windowLog, data);
        }, out);
    }

private:
    static constexpr std::uint8_t kDifferences = 129;
    /** Level 10 needs 15 MB more memory, and the result is only 1% smaller. */
    static constexpr int kMaxLevel = 7;
    /** Higher levels are 8 times slower for a photo, and the result is larger. */
    static constexpr int kDifferenceLevel = 1;

    bool putManyColors(const PixelBlock& block, const Rect& tile,
                       const PixelBytes& bytes) override {
        // Formats with fewer bytes have more than one color in a byte.
        if (bytes.count != kDifferenceBytes) return false;
        tiles_.u8(kDifferences);
        const auto count = static_cast<std::size_t>(tile.width * tile.height);
        std::uint8_t* p = differences_.extend(count * kDifferenceBytes);
        const auto width = static_cast<std::size_t>(tile.width);
        std::array<std::uint32_t, 64> changes;
        std::span<const std::uint32_t> above;
        for (int y = 0; y < tile.height; ++y) {
            const auto row = block.row(tile.x, tile.y + y, tile.width);
            if (above.empty()) {
                changes[0] = row[0];
                for (std::size_t x = 1; x < width; ++x) {
                    changes[x] = subtractBytes(row[x], row[x - 1]);
                }
            } else {
                changes[0] = subtractBytes(row[0], above[0]);
                for (std::size_t x = 1; x < width; ++x) {
                    changes[x] = subtractBytes(row[x], averageBytes(row[x - 1], above[x]));
                }
            }
            for (std::size_t part = 0; part < kDifferenceBytes; ++part) {
                std::uint8_t* destination = p + part * count;
                const int shift = bytes.shifts[part];
                for (std::size_t x = 0; x < width; ++x) {
                    destination[x] = static_cast<std::uint8_t>(changes[x] >> shift);
                }
            }
            p += width;
            above = row;
        }
        return true;
    }

    ByteWriter differences_;
    ZstdWriter tileStream_;
    ZstdWriter differenceStream_;
};

/** Tight: one color, a palette or all of the pixels, that zlib compresses. */
class TightEncoder final : public EncoderFor<encoding::kTight, 128, 128> {
public:
    void encode(const PixelBlock& block, const PixelFormat& format, const Compression& compression,
                ByteWriter& out) override {
        const int level = compression.level;
        const PixelBytes& bytes = format.tight();
        palette_.clear();
        bool full = false;
        std::uint32_t last = ~block.pixels[0];
        for (const std::uint32_t pixel : block.pixels) {
            if (pixel == last) continue;
            last = pixel;
            if (palette_.add(pixel) < 0) {
                full = true;
                break;
            }
        }
        const int colors = palette_.size();
        if (colors == 1) {
            out.u8(kFill);
            return bytes.put(out, block.pixels[0]);
        }
        data_.clear();
        const int pixels = block.width * block.height;
        if (full || (colors > 2 && colors * bytes.count + pixels >= pixels * bytes.count)) {
            out.u8(kFullStream << 4);
            bytes.put(data_, block.pixels);
            return finish(kFullStream, level, out);
        }
        const int stream = colors == 2 ? kTwoColorStream : kPaletteStream;
        out.u8(static_cast<std::uint8_t>(kExplicitFilter | stream << 4)).u8(kPaletteFilter);
        out.u8(static_cast<std::uint8_t>(colors - 1));
        bytes.put(out, palette_.colors());
        if (colors == 2) {
            const std::uint32_t second = palette_.colors()[1];
            putPacked(block, {0, 0, block.width, block.height}, 1,
                      [&](std::uint32_t color) { return color == second ? 1 : 0; }, data_);
        } else {
            std::uint8_t* p = data_.extend(block.pixels.size());
            for (const std::uint32_t pixel : block.pixels) {
                *p++ = static_cast<std::uint8_t>(palette_.add(pixel));
            }
        }
        finish(stream, level, out);
    }

private:
    static constexpr std::uint8_t kFill = 0x80;
    static constexpr std::uint8_t kExplicitFilter = 0x40;
    static constexpr std::uint8_t kPaletteFilter = 1;
    static constexpr int kFullStream = 0;
    static constexpr int kTwoColorStream = 1;
    static constexpr int kPaletteStream = 2;
    static constexpr std::size_t kMinToCompress = 12;

    /**
     * Write the data. Very small data has no compression.
     * @param stream  The number of the zlib stream.
     * @param level   The zlib level.
     * @param out     The destination.
     */
    void finish(int stream, int level, ByteWriter& out) {
        if (data_.size() < kMinToCompress) {
            out.bytes(data_.data());
            return;
        }
        compressed_.clear();
        streams_[static_cast<std::size_t>(stream)].compress(data_.data(), level, compressed_);
        // The length has one, two or three bytes, with 7 bits in the first two.
        const std::size_t size = compressed_.size();
        out.u8(static_cast<std::uint8_t>((size & 0x7F) | (size > 0x7F ? 0x80 : 0)));
        if (size > 0x7F) {
            out.u8(static_cast<std::uint8_t>((size >> 7 & 0x7F) | (size > 0x3FFF ? 0x80 : 0)));
        }
        if (size > 0x3FFF) out.u8(static_cast<std::uint8_t>(size >> 14));
        out.bytes(compressed_.data());
    }

    Palette palette_;
    ByteWriter data_;
    ByteWriter compressed_;
    std::array<DeflateWriter, 3> streams_;
};

}  // namespace

std::unique_ptr<Encoder> makeEncoder(std::int32_t encoding) {
    switch (encoding) {
        case encoding::kZstd: return std::make_unique<ZstdEncoder>();
        case encoding::kZrle: return std::make_unique<ZrleEncoder>();
        case encoding::kTight: return std::make_unique<TightEncoder>();
        case encoding::kHextile: return std::make_unique<HextileEncoder>();
        case encoding::kRaw: return std::make_unique<RawEncoder>();
        default: return nullptr;
    }
}

}  // namespace solidvnc::rfb
