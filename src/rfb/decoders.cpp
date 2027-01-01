// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "decoder.h"

#include <algorithm>
#include <array>
#include <cstring>

#include "differences.h"
#include "expanding_reader.h"
#include "pixels.h"
#include "solidvnc/base/error.h"
#include "solidvnc/rfb/encodings.h"
#include "zstd_codec.h"

namespace solidvnc::rfb {
namespace {

/**
 * Make sure that a small rectangle is in its larger rectangle.
 * @param inner  The small rectangle, relative to the larger one.
 * @param outer  The larger rectangle.
 * @return The small rectangle with its position in the picture.
 */
Rect place(const Rect& inner, const Rect& outer) {
    if (!inner.fitsIn({outer.width, outer.height})) {
        throw ProtocolError("A rectangle is not in its area.");
    }
    return {outer.x + inner.x, outer.y + inner.y, inner.width, inner.height};
}

/**
 * Do a function for each tile of a rectangle, in the sequence of the RFC.
 * @param area    The rectangle.
 * @param size    The width and the height of a tile.
 * @param action  The function. Its parameter is the tile.
 */
template <class Action>
void forEachTile(const Rect& area, int size, Action action) {
    for (int y = 0; y < area.height; y += size) {
        for (int x = 0; x < area.width; x += size) {
            action(Rect{area.x + x, area.y + y, std::min(size, area.width - x),
                        std::min(size, area.height - y)});
        }
    }
}

/**
 * Read pixels without compression.
 * @param reader   The source.
 * @param area     The rectangle.
 * @param picture  The picture.
 */
void readRaw(ByteReader& reader, const Rect& area, Framebuffer& picture) {
    for (int y = 0; y < area.height; ++y) {
        readPixels<FullPixel>(reader, rowOf(picture, area, y));
    }
}

/** Raw: all of the pixels, from left to right and from top to bottom. */
class RawDecoder final : public DecoderFor<encoding::kRaw> {
public:
    void decode(ByteReader& reader, const Rect& area, Framebuffer& picture) override {
        readRaw(reader, area, picture);
    }
};

/** Zlib: Raw data that zlib compressed. */
class ZlibDecoder final : public DecoderFor<encoding::kZlib> {
public:
    void decode(ByteReader& reader, const Rect& area, Framebuffer& picture) override {
        zlib_.expand(reader, [&](ByteReader& data) { readRaw(data, area, picture); });
    }

private:
    ExpandingReader zlib_;
};

/** CopyRect: a copy of a different part of the picture. */
class CopyRectDecoder final : public DecoderFor<encoding::kCopyRect> {
public:
    void decode(ByteReader& reader, const Rect& area, Framebuffer& picture) override {
        const int x = reader.u16();
        const int y = reader.u16();
        if (!Rect{x, y, area.width, area.height}.fitsIn(picture.size())) {
            throw ProtocolError("The source of a copy is not in the picture.");
        }
        picture.copy(area, {x, y});
    }
};

/** RRE: a background with rectangles of one color. */
class RreDecoder final : public DecoderFor<encoding::kRre> {
public:
    void decode(ByteReader& reader, const Rect& area, Framebuffer& picture) override {
        const std::uint32_t count = reader.u32();
        picture.fill(area, readPixel<FullPixel>(reader));
        for (std::uint32_t i = 0; i < count; ++i) {
            const Pixel color = readPixel<FullPixel>(reader);
            const int x = reader.u16();
            const int y = reader.u16();
            const int width = reader.u16();
            const int height = reader.u16();
            picture.fill(place({x, y, width, height}, area), color);
        }
    }
};

/** Hextile: tiles of 16 x 16 pixels, each with a background and rectangles. */
class HextileDecoder final : public DecoderFor<encoding::kHextile> {
public:
    void decode(ByteReader& reader, const Rect& area, Framebuffer& picture) override {
        // The two colors stay the same until a tile changes them.
        Pixel background = 0;
        Pixel foreground = 0;
        forEachTile(area, 16, [&](const Rect& tile) {
            const std::uint8_t mode = reader.u8();
            if (mode & kRawTile) return readRaw(reader, tile, picture);
            if (mode & kBackground) background = readPixel<FullPixel>(reader);
            if (mode & kForeground) foreground = readPixel<FullPixel>(reader);
            picture.fill(tile, background);
            if (!(mode & kSubrects)) return;
            for (int count = reader.u8(); count > 0; --count) {
                const Pixel color =
                    mode & kSubrectColors ? readPixel<FullPixel>(reader) : foreground;
                const std::uint8_t* p = reader.take(2);
                const Rect part{p[0] >> 4, p[0] & 15, (p[1] >> 4) + 1, (p[1] & 15) + 1};
                picture.fill(place(part, tile), color);
            }
        });
    }

private:
    static constexpr std::uint8_t kRawTile = 1;
    static constexpr std::uint8_t kBackground = 2;
    static constexpr std::uint8_t kForeground = 4;
    static constexpr std::uint8_t kSubrects = 8;
    static constexpr std::uint8_t kSubrectColors = 16;
};

/** Reads the tiles that TRLE and ZRLE have in common. */
class RunLengthTiles {
public:
    /**
     * Prepare to read the tiles of one rectangle.
     * @param reader   The source, after decompression.
     * @param picture  The picture.
     * @param reuse    True if a tile can use the palette of the tile before it (TRLE).
     * @param smooth   Receives the tiles that have differences (zstd), or null.
     */
    RunLengthTiles(ByteReader& reader, Framebuffer& picture, bool reuse,
                   std::vector<Rect>* smooth = nullptr)
        : reader_(reader), picture_(picture), reuse_(reuse), smooth_(smooth) {}

    /**
     * Read one tile.
     * @param tile  The tile. It is not larger than 64 x 64 pixels.
     */
    void read(const Rect& tile) {
        const std::uint8_t mode = reader_.u8();
        if (mode == 0) {
            for (int y = 0; y < tile.height; ++y) {
                readPixels<CompactPixel>(reader_, rowOf(picture_, tile, y));
            }
        } else if (mode == 1) {
            picture_.fill(tile, readPixel<CompactPixel>(reader_));
        } else if (mode <= 16) {
            readPalette(mode);
            readPacked(tile);
        } else if (mode == 127 && reuse_) {
            readPacked(tile);
        } else if (mode == 128) {
            readRuns(tile, [this] {
                const Pixel color = readPixel<CompactPixel>(reader_);
                return Run{color, runLength()};
            });
        } else if (mode == 129 && smooth_ != nullptr) {
            smooth_->push_back(tile);
        } else if (mode >= 130 || (mode == 129 && reuse_)) {
            if (mode >= 130) readPalette(mode - 128);
            readRuns(tile, [this] {
                const std::uint8_t index = reader_.u8();
                return Run{color(index & 127), index & 128 ? runLength() : 1};
            });
        } else {
            throw ProtocolError("A tile has an unknown type.");
        }
    }

private:
    /** Pixels of the same color, one after the other. */
    struct Run {
        Pixel color;
        int length;
    };

    /**
     * Read the colors of a tile.
     * @param count  The number of colors, from 2 to 127.
     */
    void readPalette(int count) {
        readPixels<CompactPixel>(reader_, std::span(palette_).first(count));
        paletteSize_ = count;
    }

    /**
     * Get a color of the palette.
     * @param index  The position in the palette.
     */
    Pixel color(int index) const {
        if (index >= paletteSize_) throw ProtocolError("A tile uses a color that is not there.");
        return palette_[static_cast<std::size_t>(index)];
    }

    /** Read a run length. Each byte of 255 adds to the byte after it. */
    int runLength() {
        int length = 1;
        std::uint8_t part = 0;
        do {
            part = reader_.u8();
            length += part;
            if (length > 64 * 64) throw ProtocolError("A run is longer than its tile.");
        } while (part == 255);
        return length;
    }

    /**
     * Read a tile where 1, 2 or 4 bits give the palette index of a pixel.
     * @param tile  The tile.
     */
    void readPacked(const Rect& tile) {
        if (paletteSize_ < 2 || paletteSize_ > 16) {
            throw ProtocolError("A tile uses a palette that is not there.");
        }
        const int bits = paletteSize_ == 2 ? 1 : paletteSize_ <= 4 ? 2 : 4;
        const int mask = (1 << bits) - 1;
        const auto rowBytes = static_cast<std::size_t>((tile.width * bits + 7) / 8);
        for (int y = 0; y < tile.height; ++y) {
            const std::uint8_t* p = reader_.take(rowBytes);
            const std::span<Pixel> row = rowOf(picture_, tile, y);
            int shift = 8;
            for (Pixel& pixel : row) {
                shift -= bits;
                pixel = color(*p >> shift & mask);
                if (shift == 0) {
                    shift = 8;
                    ++p;
                }
            }
        }
    }

    /**
     * Read runs until the tile is full.
     * @param tile  The tile.
     * @param next  A function that reads one run.
     */
    template <class Next>
    void readRuns(const Rect& tile, Next next) {
        int x = 0;
        int y = 0;
        for (int left = tile.width * tile.height; left > 0;) {
            Run run = next();
            if (run.length > left) throw ProtocolError("A run is longer than its tile.");
            left -= run.length;
            // A run can continue on the subsequent rows.
            while (run.length > 0) {
                const int count = std::min(run.length, tile.width - x);
                std::fill_n(picture_.row(tile.y + y) + tile.x + x, count, run.color);
                run.length -= count;
                x += count;
                if (x == tile.width) {
                    x = 0;
                    ++y;
                }
            }
        }
    }

    ByteReader& reader_;
    Framebuffer& picture_;
    const bool reuse_;
    std::vector<Rect>* const smooth_;
    std::array<Pixel, 128> palette_{};
    int paletteSize_ = 0;
};

/** TRLE: tiles of 16 x 16 pixels with palettes and runs. */
class TrleDecoder final : public DecoderFor<encoding::kTrle> {
public:
    void decode(ByteReader& reader, const Rect& area, Framebuffer& picture) override {
        RunLengthTiles tiles(reader, picture, true);
        forEachTile(area, 16, [&](const Rect& tile) { tiles.read(tile); });
    }
};

/** ZRLE: tiles of 64 x 64 pixels with palettes and runs, that zlib compressed. */
class ZrleDecoder final : public DecoderFor<encoding::kZrle> {
public:
    void decode(ByteReader& reader, const Rect& area, Framebuffer& picture) override {
        zlib_.expand(reader, [&](ByteReader& data) {
            RunLengthTiles tiles(data, picture, false);
            forEachTile(area, 64, [&](const Rect& tile) { tiles.read(tile); });
        });
    }

private:
    ExpandingReader zlib_;
};

/**
 * Zstd: the tiles of ZRLE, and tiles of differences for photos. The
 * differences come after the other tiles, in a zstd stream of their own.
 */
class ZstdDecoder final : public DecoderFor<encoding::kZstd> {
public:
    /**
     * Make a decoder.
     * @param windowLog  The largest window to accept, as a power of 2.
     */
    explicit ZstdDecoder(int windowLog)
        : tiles_(makeZstdExpander(windowLog)), differences_(makeZstdExpander(windowLog)) {}

    void decode(ByteReader& reader, const Rect& area, Framebuffer& picture) override {
        smooth_.clear();
        tiles_.expand(reader, [&](ByteReader& data) {
            RunLengthTiles tiles(data, picture, false, &smooth_);
            forEachTile(area, kTile, [&](const Rect& tile) { tiles.read(tile); });
        });
        if (smooth_.empty()) return;
        differences_.expand(reader, [&](ByteReader& data) {
            for (const Rect& tile : smooth_) readDifferences(data, tile, picture);
        });
    }

private:
    static constexpr int kTile = 64;

    /**
     * Read a tile of differences. It has all of the blue bytes, then all of
     * the green bytes and then all of the red bytes.
     * @param data     The decompressed data.
     * @param tile     The tile.
     * @param picture  The picture.
     */
    void readDifferences(ByteReader& data, const Rect& tile, Framebuffer& picture) {
        const auto count = static_cast<std::size_t>(tile.width * tile.height);
        data.read(std::span(bytes_).first(count * kDifferenceBytes));
        const std::uint8_t* p = bytes_.data();
        const Pixel* above = nullptr;
        for (int y = 0; y < tile.height; ++y) {
            const std::span<Pixel> row = rowOf(picture, tile, y);
            Pixel left = above != nullptr ? above[0] : 0;
            for (std::size_t x = 0; x < row.size(); ++x, ++p) {
                const Pixel change = Pixel{p[0]} | Pixel{p[count]} << 8 | Pixel{p[2 * count]} << 16;
                const Pixel guess = above != nullptr ? averageBytes(left, above[x]) : left;
                row[x] = left = addBytes(guess, change);
            }
            above = row.data();
        }
    }

    ExpandingReader tiles_;
    ExpandingReader differences_;
    std::vector<Rect> smooth_;  ///< The tiles of differences in this rectangle.
    std::array<std::uint8_t, kTile * kTile * kDifferenceBytes> bytes_;
};

/** Tight: one of three filters, then one of four zlib streams. */
class TightDecoder final : public DecoderFor<encoding::kTight> {
public:
    void decode(ByteReader& reader, const Rect& area, Framebuffer& picture) override {
        const std::uint8_t control = reader.u8();
        for (std::size_t i = 0; i < streams_.size(); ++i) {
            if (control >> i & 1) streams_[i].reset();
        }
        const int type = control >> 4;
        if (type == kFill) return picture.fill(area, readPixel<TightPixel>(reader));
        // The client does not offer JPEG, thus a server must not send it.
        if (type > kFill) throw ProtocolError("A Tight rectangle has an unknown type.");

        const int filter = type & kExplicitFilter ? reader.u8() : kCopyFilter;
        ExpandingReader& stream = streams_[static_cast<std::size_t>(type & 3)];
        if (filter == kCopyFilter) {
            readData(reader, stream, area, area.width * TightPixel::kSize, [&](ByteReader& data) {
                for (int y = 0; y < area.height; ++y) {
                    readPixels<TightPixel>(data, rowOf(picture, area, y));
                }
            });
        } else if (filter == kPaletteFilter) {
            const int count = reader.u8() + 1;
            readPixels<TightPixel>(reader, std::span(palette_).first(count));
            const int rowBytes = count == 2 ? (area.width + 7) / 8 : area.width;
            readData(reader, stream, area, rowBytes, [&](ByteReader& data) {
                count == 2 ? readTwoColors(data, area, picture)
                           : readIndexes(data, area, picture, count);
            });
        } else if (filter == kGradientFilter) {
            readData(reader, stream, area, area.width * TightPixel::kSize,
                     [&](ByteReader& data) { readGradient(data, area, picture); });
        } else {
            throw ProtocolError("A Tight rectangle has an unknown filter.");
        }
    }

private:
    static constexpr int kFill = 8;
    static constexpr int kExplicitFilter = 4;
    static constexpr int kCopyFilter = 0;
    static constexpr int kPaletteFilter = 1;
    static constexpr int kGradientFilter = 2;
    static constexpr std::uint64_t kMinToCompress = 12;

    /**
     * Read the data of a rectangle. Very small data has no compression.
     * @param reader    The data from the server.
     * @param stream    The zlib stream.
     * @param area      The rectangle.
     * @param rowBytes  The length of one row after decompression.
     * @param body      A function that reads the decompressed data.
     */
    template <class Body>
    void readData(ByteReader& reader, ExpandingReader& stream, const Rect& area, int rowBytes,
                  Body body) {
        const auto total = static_cast<std::uint64_t>(rowBytes) *
                           static_cast<std::uint64_t>(area.height);
        if (total < kMinToCompress) return body(reader);
        const std::uint32_t length = compactLength(reader);
        body(stream.begin(reader, length));
        stream.end();
    }

    /**
     * Read a length of one, two or three bytes.
     * @param reader  The data from the server.
     */
    static std::uint32_t compactLength(ByteReader& reader) {
        std::uint32_t part = reader.u8();
        std::uint32_t length = part & 0x7F;
        if (part & 0x80) {
            part = reader.u8();
            length |= (part & 0x7F) << 7;
            if (part & 0x80) length |= std::uint32_t{reader.u8()} << 14;
        }
        return length;
    }

    /**
     * Read rows with one bit for each pixel.
     * @param data     The decompressed data.
     * @param area     The rectangle.
     * @param picture  The picture.
     */
    void readTwoColors(ByteReader& data, const Rect& area, Framebuffer& picture) {
        for (int y = 0; y < area.height; ++y) {
            const std::uint8_t* p = data.take(static_cast<std::size_t>((area.width + 7) / 8));
            const std::span<Pixel> row = rowOf(picture, area, y);
            for (std::size_t x = 0; x < row.size(); ++x) {
                row[x] = palette_[p[x / 8] >> (7 - x % 8) & 1];
            }
        }
    }

    /**
     * Read rows with one byte for each pixel.
     * @param data     The decompressed data.
     * @param area     The rectangle.
     * @param picture  The picture.
     * @param count    The number of colors in the palette.
     */
    void readIndexes(ByteReader& data, const Rect& area, Framebuffer& picture, int count) {
        // The other indexes are not correct. Black is safer than an old color.
        std::fill(palette_.begin() + count, palette_.end(), Pixel{0});
        for (int y = 0; y < area.height; ++y) {
            const std::uint8_t* p = data.take(static_cast<std::size_t>(area.width));
            for (Pixel& pixel : rowOf(picture, area, y)) pixel = palette_[*p++];
        }
    }

    /**
     * Read rows where each color is the difference from a prediction. The
     * prediction is left + above - above left, from 0 to 255.
     * @param data     The decompressed data.
     * @param area     The rectangle.
     * @param picture  The picture.
     */
    static void readGradient(ByteReader& data, const Rect& area, Framebuffer& picture) {
        for (int y = 0; y < area.height; ++y) {
            const std::span<Pixel> row = rowOf(picture, area, y);
            readPixels<TightPixel>(data, row);
            const Pixel* above = y > 0 ? rowOf(picture, area, y - 1).data() : nullptr;
            // Keep the three color parts apart, because each one has its limits.
            std::array<int, 3> left{};
            std::array<int, 3> corner{};
            for (std::size_t x = 0; x < row.size(); ++x) {
                const Pixel up = above != nullptr ? above[x] : 0;
                Pixel result = 0;
                for (std::size_t part = 0; part < 3; ++part) {
                    const auto shift = 8 * part;
                    const int upPart = static_cast<int>(up >> shift & 255);
                    const int guess = std::clamp(left[part] + upPart - corner[part], 0, 255);
                    left[part] = (guess + static_cast<int>(row[x] >> shift & 255)) & 255;
                    corner[part] = upPart;
                    result |= static_cast<Pixel>(left[part]) << shift;
                }
                row[x] = result;
            }
        }
    }

    std::array<ExpandingReader, 4> streams_;
    std::array<Pixel, 256> palette_{};
};

}  // namespace

std::vector<std::unique_ptr<Decoder>> makeDecoders(int windowLog) {
    // docs/benchmarks.md gives the reasons for this sequence.
    std::vector<std::unique_ptr<Decoder>> list;
    list.push_back(std::make_unique<CopyRectDecoder>());
    if (windowLog != 0) list.push_back(std::make_unique<ZstdDecoder>(windowLog));
    list.push_back(std::make_unique<ZrleDecoder>());
    list.push_back(std::make_unique<TightDecoder>());
    list.push_back(std::make_unique<ZlibDecoder>());
    list.push_back(std::make_unique<HextileDecoder>());
    list.push_back(std::make_unique<TrleDecoder>());
    list.push_back(std::make_unique<RreDecoder>());
    list.push_back(std::make_unique<RawDecoder>());
    return list;
}

}  // namespace solidvnc::rfb
