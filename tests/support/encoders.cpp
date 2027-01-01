// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "encoders.h"

#include <algorithm>
#include <array>
#include <functional>
#include <stdexcept>
#include <string>

#include <zlib.h>
#include <zstd.h>

#include "solidvnc/rfb/encodings.h"

namespace solidvnc::test {
namespace {

namespace enc = rfb::encoding;

/** Compresses data to one zlib stream that continues in the next call. */
class Deflater {
public:
    Deflater() {
        if (deflateInit(&zlib_, 6) != Z_OK) throw std::runtime_error("deflateInit failed");
    }
    ~Deflater() { deflateEnd(&zlib_); }
    Deflater(const Deflater&) = delete;
    Deflater& operator=(const Deflater&) = delete;

    /**
     * Compress one block and complete it.
     * @param data  The data.
     */
    std::vector<std::uint8_t> compress(std::span<const std::uint8_t> data) {
        std::vector<std::uint8_t> out;
        std::array<std::uint8_t, 16384> part;
        zlib_.next_in = const_cast<Bytef*>(data.data());
        zlib_.avail_in = static_cast<uInt>(data.size());
        do {
            zlib_.next_out = part.data();
            zlib_.avail_out = static_cast<uInt>(part.size());
            deflate(&zlib_, Z_SYNC_FLUSH);
            out.insert(out.end(), part.begin(), part.end() - zlib_.avail_out);
        } while (zlib_.avail_out == 0);
        return out;
    }

private:
    z_stream zlib_{};
};

/** Compresses data to one zstd stream that continues in the next call. */
class ZstdStream {
public:
    ZstdStream() { ZSTD_CCtx_setParameter(zstd_, ZSTD_c_windowLog, 17); }
    ~ZstdStream() { ZSTD_freeCCtx(zstd_); }
    ZstdStream(const ZstdStream&) = delete;
    ZstdStream& operator=(const ZstdStream&) = delete;

    /**
     * Compress one block, complete it, and write it after its length.
     * @param data  The data.
     * @param out   The destination.
     */
    void compress(std::span<const std::uint8_t> data, ByteWriter& out) {
        std::vector<std::uint8_t> result(ZSTD_compressBound(data.size()) + 64);
        ZSTD_inBuffer from{data.data(), data.size(), 0};
        ZSTD_outBuffer to{result.data(), result.size(), 0};
        if (ZSTD_compressStream2(zstd_, &to, &from, ZSTD_e_flush) != 0) {
            throw std::runtime_error("ZSTD_compressStream2 failed");
        }
        out.u32(static_cast<std::uint32_t>(to.pos)).bytes(std::span(result).first(to.pos));
    }

private:
    ZSTD_CCtx* zstd_ = ZSTD_createCCtx();
};

/**
 * Write a full pixel (little-endian, 4 bytes).
 * @param out    The destination.
 * @param color  The color.
 */
void putFull(ByteWriter& out, Pixel color) {
    // The fourth byte has no function. Its value here finds clients that use it.
    out.u8(static_cast<std::uint8_t>(color)).u8(static_cast<std::uint8_t>(color >> 8))
        .u8(static_cast<std::uint8_t>(color >> 16)).u8(0xA5);
}

/**
 * Write a compressed pixel (blue, green, red).
 * @param out    The destination.
 * @param color  The color.
 */
void putCompact(ByteWriter& out, Pixel color) {
    out.u8(static_cast<std::uint8_t>(color)).u8(static_cast<std::uint8_t>(color >> 8))
        .u8(static_cast<std::uint8_t>(color >> 16));
}

/**
 * Write a Tight pixel (red, green, blue).
 * @param out    The destination.
 * @param color  The color.
 */
void putTight(ByteWriter& out, Pixel color) {
    out.u8(static_cast<std::uint8_t>(color >> 16)).u8(static_cast<std::uint8_t>(color >> 8))
        .u8(static_cast<std::uint8_t>(color));
}

/**
 * Do a function for each pixel, from left to right and from top to bottom.
 * @param picture  The picture.
 * @param area     The rectangle.
 * @param action   The function. Its parameter is the color.
 */
template <class Action>
void forEachPixel(const Framebuffer& picture, const Rect& area, Action action) {
    for (int y = area.y; y < area.y + area.height; ++y) {
        const Pixel* row = picture.row(y) + area.x;
        std::for_each(row, row + area.width, action);
    }
}

/**
 * Find the colors of a rectangle, in the sequence that they occur.
 * @param picture  The picture.
 * @param area     The rectangle.
 * @param limit    The function stops when it has more colors than this.
 */
std::vector<Pixel> findColors(const Framebuffer& picture, const Rect& area, std::size_t limit) {
    std::vector<Pixel> colors;
    forEachPixel(picture, area, [&](Pixel color) {
        if (colors.size() > limit) return;
        if (std::find(colors.begin(), colors.end(), color) == colors.end()) {
            colors.push_back(color);
        }
    });
    return colors;
}

/**
 * Get the position of a color in a list.
 * @param colors  The list.
 * @param color   The color.
 */
int indexOf(const std::vector<Pixel>& colors, Pixel color) {
    return static_cast<int>(std::find(colors.begin(), colors.end(), color) - colors.begin());
}

/**
 * Do a function for each tile.
 * @param area    The rectangle.
 * @param size    The side of a tile.
 * @param action  The function. Its parameter is the tile.
 */
void tiles(const Rect& area, int size, const std::function<void(const Rect&)>& action) {
    for (int y = 0; y < area.height; y += size) {
        for (int x = 0; x < area.width; x += size) {
            action({area.x + x, area.y + y, std::min(size, area.width - x),
                    std::min(size, area.height - y)});
        }
    }
}

/**
 * Do a function for each horizontal run that does not have the background color.
 * @param picture     The picture.
 * @param area        The rectangle.
 * @param background  The background color.
 * @param action      The function: x and y in the rectangle, the length, the color.
 */
template <class Action>
void forEachRun(const Framebuffer& picture, const Rect& area, Pixel background, Action action) {
    for (int y = 0; y < area.height; ++y) {
        const Pixel* row = picture.row(area.y + y) + area.x;
        for (int x = 0; x < area.width;) {
            int end = x + 1;
            while (end < area.width && row[end] == row[x]) ++end;
            if (row[x] != background) action(x, y, end - x, row[x]);
            x = end;
        }
    }
}

/**
 * Supplies the encoding number.
 * @tparam Number  The number.
 */
template <std::int32_t Number>
class EncoderFor : public Encoder {
public:
    std::int32_t encoding() const final { return Number; }
};

/** Makes Raw data. */
class RawEncoder final : public EncoderFor<enc::kRaw> {
public:
    void encode(const Framebuffer& picture, const Rect& area, ByteWriter& out) override {
        forEachPixel(picture, area, [&](Pixel color) { putFull(out, color); });
    }
};

/** Makes Zlib data. */
class ZlibEncoder final : public EncoderFor<enc::kZlib> {
public:
    void encode(const Framebuffer& picture, const Rect& area, ByteWriter& out) override {
        ByteWriter raw;
        forEachPixel(picture, area, [&](Pixel color) { putFull(raw, color); });
        const auto data = deflater_.compress(raw.data());
        out.u32(static_cast<std::uint32_t>(data.size())).bytes(data);
    }

private:
    Deflater deflater_;
};

/** Makes RRE data. */
class RreEncoder final : public EncoderFor<enc::kRre> {
public:
    void encode(const Framebuffer& picture, const Rect& area, ByteWriter& out) override {
        const Pixel background = picture.row(area.y)[area.x];
        ByteWriter parts;
        std::uint32_t count = 0;
        forEachRun(picture, area, background, [&](int x, int y, int length, Pixel color) {
            putFull(parts, color);
            parts.u16(static_cast<std::uint16_t>(x)).u16(static_cast<std::uint16_t>(y))
                .u16(static_cast<std::uint16_t>(length)).u16(1);
            ++count;
        });
        out.u32(count);
        putFull(out, background);
        out.bytes(parts.data());
    }
};

/** Makes Hextile data. */
class HextileEncoder final : public EncoderFor<enc::kHextile> {
public:
    void encode(const Framebuffer& picture, const Rect& area, ByteWriter& out) override {
        // -1 is "no color yet".
        std::int64_t background = -1;
        std::int64_t foreground = -1;
        tiles(area, 16, [&](const Rect& tile) {
            const auto colors = findColors(picture, tile, 2);
            const Pixel first = colors[0];
            ByteWriter parts;
            int count = 0;
            const bool manyColors = colors.size() > 2;
            forEachRun(picture, tile, first, [&](int x, int y, int length, Pixel color) {
                if (manyColors) putFull(parts, color);
                parts.u8(static_cast<std::uint8_t>(x << 4 | y))
                    .u8(static_cast<std::uint8_t>((length - 1) << 4));
                ++count;
            });
            const auto rawSize = static_cast<std::size_t>(tile.width * tile.height * 4);
            if (count > 255 || parts.data().size() >= rawSize) {
                out.u8(1);
                return forEachPixel(picture, tile, [&](Pixel color) { putFull(out, color); });
            }
            int mode = 0;
            if (background != first) mode |= 2;
            if (colors.size() == 2 && foreground != colors[1]) mode |= 4;
            if (count > 0) mode |= 8;
            if (manyColors) mode |= 16;
            out.u8(static_cast<std::uint8_t>(mode));
            if (mode & 2) putFull(out, first);
            if (mode & 4) putFull(out, colors[1]);
            if (count > 0) out.u8(static_cast<std::uint8_t>(count)).bytes(parts.data());
            background = first;
            if (mode & 4) foreground = colors[1];
        });
    }
};

/**
 * Write a TRLE or ZRLE tile. The number of colors selects the tile type.
 * @param picture  The picture.
 * @param tile     The tile.
 * @param before   The palette of the tile before, or null for ZRLE.
 * @param out      The destination.
 */
void putTile(const Framebuffer& picture, const Rect& tile, std::vector<Pixel>* before,
             ByteWriter& out) {
    const auto colors = findColors(picture, tile, 127);
    std::vector<std::pair<Pixel, int>> runs;
    forEachPixel(picture, tile, [&](Pixel color) {
        if (runs.empty() || runs.back().first != color) runs.push_back({color, 0});
        ++runs.back().second;
    });
    const auto putLength = [&](int length) {
        for (--length; length >= 255; length -= 255) out.u8(255);
        out.u8(static_cast<std::uint8_t>(length));
    };
    const int pixels = tile.width * tile.height;
    const auto count = static_cast<std::uint8_t>(colors.size());
    const bool fewRuns = static_cast<int>(runs.size()) * 4 < pixels;

    if (colors.size() == 1) {
        out.u8(1);
        putCompact(out, colors[0]);
    } else if (colors.size() > 127) {
        out.u8(fewRuns ? 128 : 0);
        if (fewRuns) {
            for (const auto& [color, length] : runs) {
                putCompact(out, color);
                putLength(length);
            }
        } else {
            forEachPixel(picture, tile, [&](Pixel color) { putCompact(out, color); });
        }
    } else {
        const bool packed = colors.size() <= 16 && !fewRuns;
        const bool reuse = before != nullptr && *before == colors;
        out.u8(reuse ? (packed ? 127 : 129)
                     : static_cast<std::uint8_t>(packed ? count : 128 + count));
        if (!reuse) {
            for (const Pixel color : colors) putCompact(out, color);
        }
        if (before != nullptr) *before = colors;
        if (!packed) {
            for (const auto& [color, length] : runs) {
                const int index = indexOf(colors, color);
                out.u8(static_cast<std::uint8_t>(length == 1 ? index : index | 128));
                if (length > 1) putLength(length);
            }
            return;
        }
        const int bits = count == 2 ? 1 : count <= 4 ? 2 : 4;
        for (int y = 0; y < tile.height; ++y) {
            unsigned value = 0;
            int used = 0;
            forEachPixel(picture, {tile.x, tile.y + y, tile.width, 1}, [&](Pixel color) {
                value = value << bits | static_cast<unsigned>(indexOf(colors, color));
                used += bits;
                if (used == 8) {
                    out.u8(static_cast<std::uint8_t>(value));
                    value = 0;
                    used = 0;
                }
            });
            if (used > 0) out.u8(static_cast<std::uint8_t>(value << (8 - used)));
        }
    }
}

/** Makes TRLE data. */
class TrleEncoder final : public EncoderFor<enc::kTrle> {
public:
    void encode(const Framebuffer& picture, const Rect& area, ByteWriter& out) override {
        std::vector<Pixel> palette;
        tiles(area, 16, [&](const Rect& tile) { putTile(picture, tile, &palette, out); });
    }
};

/** Makes ZRLE data. */
class ZrleEncoder final : public EncoderFor<enc::kZrle> {
public:
    void encode(const Framebuffer& picture, const Rect& area, ByteWriter& out) override {
        ByteWriter raw;
        tiles(area, 64, [&](const Rect& tile) { putTile(picture, tile, nullptr, raw); });
        const auto data = deflater_.compress(raw.data());
        out.u32(static_cast<std::uint32_t>(data.size())).bytes(data);
    }

private:
    Deflater deflater_;
};

/** Makes data for the zstd encoding of SolidVNC. */
class ZstdEncoder final : public EncoderFor<enc::kZstd> {
public:
    void encode(const Framebuffer& picture, const Rect& area, ByteWriter& out) override {
        ByteWriter raw, differences;
        tiles(area, 64, [&](const Rect& tile) {
            if (findColors(picture, tile, 127).size() <= 127) {
                return putTile(picture, tile, nullptr, raw);
            }
            raw.u8(129);
            putDifferences(picture, tile, differences);
        });
        tiles_.compress(raw.data(), out);
        if (differences.size() != 0) differences_.compress(differences.data(), out);
    }

private:
    /**
     * Write the blue, green and red differences of a tile.
     * @param picture  The picture.
     * @param tile     The tile.
     * @param out      The destination.
     */
    static void putDifferences(const Framebuffer& picture, const Rect& tile, ByteWriter& out) {
        for (int shift = 0; shift <= 16; shift += 8) {
            const auto channel = [&](int x, int y) {
                return static_cast<int>(picture.row(tile.y + y)[tile.x + x] >> shift & 255);
            };
            for (int y = 0; y < tile.height; ++y) {
                for (int x = 0; x < tile.width; ++x) {
                    const int left = x > 0 ? channel(x - 1, y) : y > 0 ? channel(x, y - 1) : 0;
                    const int above = y > 0 ? channel(x, y - 1) : left;
                    out.u8(static_cast<std::uint8_t>(channel(x, y) - (left + above) / 2));
                }
            }
        }
    }

    ZstdStream tiles_;
    ZstdStream differences_;
};

/** Makes Tight data without JPEG. */
class TightEncoder final : public EncoderFor<enc::kTight> {
public:
    /**
     * Make an encoder.
     * @param filter  The filter.
     */
    explicit TightEncoder(TightFilter filter) : filter_(filter) {}

    void encode(const Framebuffer& picture, const Rect& area, ByteWriter& out) override {
        const auto colors = findColors(picture, area, 256);
        if (colors.size() == 1) {
            out.u8(0x80);
            return putTight(out, colors[0]);
        }
        ByteWriter raw;
        if (filter_ == TightFilter::Gradient) {
            out.u8(0x40 | 3 << 4).u8(2);
            gradient(picture, area, raw);
            return finish(3, raw, out);
        }
        if (filter_ == TightFilter::Copy || colors.size() > 256) {
            out.u8(0);
            forEachPixel(picture, area, [&](Pixel color) { putTight(raw, color); });
            return finish(0, raw, out);
        }
        const int stream = colors.size() == 2 ? 1 : 2;
        out.u8(static_cast<std::uint8_t>(0x40 | stream << 4)).u8(1)
            .u8(static_cast<std::uint8_t>(colors.size() - 1));
        for (const Pixel color : colors) putTight(out, color);
        for (int y = 0; y < area.height; ++y) {
            const Pixel* row = picture.row(area.y + y) + area.x;
            for (int x = 0; x < area.width; x += stream == 1 ? 8 : 1) {
                unsigned value = 0;
                if (stream == 1) {
                    for (int bit = 0; bit < 8 && x + bit < area.width; ++bit) {
                        if (row[x + bit] == colors[1]) value |= 0x80U >> bit;
                    }
                } else {
                    value = static_cast<unsigned>(indexOf(colors, row[x]));
                }
                raw.u8(static_cast<std::uint8_t>(value));
            }
        }
        finish(stream, raw, out);
    }

private:
    /**
     * Write the difference between each pixel and its prediction.
     * @param picture  The picture.
     * @param area     The rectangle.
     * @param raw      The destination.
     */
    static void gradient(const Framebuffer& picture, const Rect& area, ByteWriter& raw) {
        const auto channel = [&](int x, int y, int shift) {
            if (x < 0 || y < 0) return 0;
            return static_cast<int>(picture.row(area.y + y)[area.x + x] >> shift & 255);
        };
        for (int y = 0; y < area.height; ++y) {
            for (int x = 0; x < area.width; ++x) {
                for (int shift = 16; shift >= 0; shift -= 8) {
                    const int guess = std::clamp(channel(x - 1, y, shift) +
                                                     channel(x, y - 1, shift) -
                                                     channel(x - 1, y - 1, shift), 0, 255);
                    raw.u8(static_cast<std::uint8_t>(channel(x, y, shift) - guess));
                }
            }
        }
    }

    /**
     * Compress the data if it is not very small.
     * @param stream  The number of the zlib stream.
     * @param raw     The data.
     * @param out     The destination.
     */
    void finish(int stream, const ByteWriter& raw, ByteWriter& out) {
        if (raw.data().size() < 12) {
            out.bytes(raw.data());
            return;
        }
        const auto data = streams_[static_cast<std::size_t>(stream)].compress(raw.data());
        const std::size_t size = data.size();
        if (size >= 1U << 22) throw std::runtime_error("The rectangle is too large for Tight.");
        out.u8(static_cast<std::uint8_t>((size & 0x7F) | (size > 0x7F ? 0x80 : 0)));
        if (size > 0x7F) {
            out.u8(static_cast<std::uint8_t>((size >> 7 & 0x7F) | (size > 0x3FFF ? 0x80 : 0)));
        }
        if (size > 0x3FFF) out.u8(static_cast<std::uint8_t>(size >> 14));
        out.bytes(data);
    }

    TightFilter filter_;
    std::array<Deflater, 4> streams_;
};

}  // namespace

std::unique_ptr<Encoder> makeEncoder(std::int32_t encoding, TightFilter filter) {
    switch (encoding) {
        case enc::kRaw: return std::make_unique<RawEncoder>();
        case enc::kZlib: return std::make_unique<ZlibEncoder>();
        case enc::kRre: return std::make_unique<RreEncoder>();
        case enc::kHextile: return std::make_unique<HextileEncoder>();
        case enc::kTrle: return std::make_unique<TrleEncoder>();
        case enc::kZrle: return std::make_unique<ZrleEncoder>();
        case enc::kZstd: return std::make_unique<ZstdEncoder>();
        case enc::kTight: return std::make_unique<TightEncoder>(filter);
        default: throw std::invalid_argument("There is no encoder for " + std::to_string(encoding));
    }
}

std::vector<std::int32_t> encoderNumbers() {
    return {enc::kRaw,  enc::kZlib, enc::kRre,  enc::kHextile,
            enc::kTrle, enc::kZrle, enc::kTight, enc::kZstd};
}

}  // namespace solidvnc::test
