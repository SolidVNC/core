// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "remote_fx.h"

#include <bit>
#include <cstdlib>

namespace solidvnc::test {

using namespace rdp;

namespace {

/** A parameter that changes with the data, as in the decoder. */
struct Adaptive {
    int value = 8;

    /** Get the number of bits. */
    int bits() const { return value >> 3; }

    /**
     * Change the parameter.
     * @param change  The change.
     */
    void add(int change) { value = std::clamp(value + change, 0, 80); }
};

/** Writes the numbers of a component. */
struct RunLengthWriter {
    BitWriter out;
    Adaptive runs;
    Adaptive codes;

    /**
     * Write a number.
     * @param code  The number.
     */
    void putCode(std::uint32_t code) {
        const int bits = codes.bits();
        const std::uint32_t ones = code >> bits;
        out.repeat(true, ones).put(0, 1).put(code & ((1U << bits) - 1), bits);
        if (ones == 0) codes.add(-2);
        if (ones > 1) codes.add(static_cast<int>(ones));
    }

    /**
     * Write zeros, and the different value after them.
     * @param zeros  The number of zeros.
     * @param value  The value.
     */
    void putRun(std::size_t zeros, int value) {
        for (; zeros >= std::size_t{1} << runs.bits(); runs.add(4)) {
            zeros -= std::size_t{1} << runs.bits();
            out.put(0, 1);
        }
        out.put(1, 1).put(static_cast<std::uint32_t>(zeros), runs.bits()).put(value < 0, 1);
        putCode(static_cast<std::uint32_t>(std::abs(value)) - 1);
        runs.add(-6);
    }
};

/**
 * Get the code of a value. The lowest bit is the sign.
 * @param value  The value.
 */
std::uint32_t codeOf(int value) {
    return static_cast<std::uint32_t>(value > 0 ? 2 * value : value < 0 ? -2 * value - 1 : 0);
}

/**
 * Get half of a sum, as the decoder of this layout.
 * @param sum     The sum.
 * @param round   1 to round up with the usual layout.
 * @param layout  The layout.
 */
int half(int sum, int round, BandLayout layout) {
    return layout == BandLayout::Usual ? (sum + round) >> 1 : sum / 2;
}

/**
 * Divide a line into its low and its high half.
 * @param line    The line.
 * @param low     The size of the low half.
 * @param layout  The layout.
 */
std::vector<int> splitLine(const std::vector<int>& line, int low, BandLayout layout) {
    const int size = static_cast<int>(line.size());
    const int high = size - low;
    const bool hasMore = low > high + 1;
    std::vector<int> result(line.size());
    /** Get a value of the line. */
    const auto at = [&](int i) { return line[static_cast<std::size_t>(i)]; };
    /** Get a place in the high half. */
    const auto highAt = [&](int i) -> int& { return result[static_cast<std::size_t>(low + i)]; };
    for (int n = 0; n < high; ++n) {
        const int after = 2 * n + 2 < size ? at(2 * n + 2) : at(2 * n);
        highAt(n) = (at(2 * n + 1) - half(at(2 * n) + after, 0, layout)) / 2;
    }
    for (int n = 0; 2 * n < size; ++n) {
        const int before = highAt(std::max(n - 1, 0));
        const int after = hasMore && n == high ? 0 : highAt(std::min(n, high - 1));
        result[static_cast<std::size_t>(n)] = at(2 * n) + half(before + after, 1, layout);
    }
    if (hasMore) result[static_cast<std::size_t>(low - 1)] = 2 * at(size - 1) - at(size - 2);
    return result;
}

/**
 * Write one number for each band.
 * @param out     The destination.
 * @param number  The number.
 */
void putBandNumbers(PduWriter& out, int number) {
    for (int i = 0; i < kBands / 2; ++i) out.u8(static_cast<std::uint8_t>(number * 17));
}

/**
 * Add a block.
 * @param out       The destination.
 * @param type      The type.
 * @param contents  The contents.
 */
void addBlock(PduWriter& out, std::uint16_t type, const PduWriter& contents) {
    out.le16(type).le32(static_cast<std::uint32_t>(contents.size() + 6)).add(contents.data());
}

/**
 * Get the number of tiles.
 * @param size  The size of the picture.
 */
Size tileCount(Size size) {
    return {(size.width + kTileSize - 1) / kTileSize, (size.height + kTileSize - 1) / kTileSize};
}

/**
 * Make the components of all tiles, with their values divided into bands.
 * @param picture  The picture.
 * @param layout   The layout of the bands.
 */
std::vector<TileComponents> splitPicture(const Framebuffer& picture, BandLayout layout) {
    std::vector<TileComponents> tiles;
    const Size count = tileCount(picture.size());
    for (int y = 0; y < count.height; ++y) {
        for (int x = 0; x < count.width; ++x) {
            TileComponents tile = makeComponents(picture, {x * kTileSize, y * kTileSize});
            for (Component& component : tile) splitBands(component, layout);
            tiles.push_back(tile);
        }
    }
    return tiles;
}

/**
 * Remove the lowest bits of a value.
 * @param value  The value.
 * @param bits   The number of bits.
 * @param small  True for the small version of the picture, which has no separate sign.
 */
int shorten(int value, int bits, bool small) {
    if (small || value >= 0) return value >> bits;
    return -(-value >> bits);
}

/**
 * Set the lowest bits of all tiles to zero.
 * @param tiles   The tiles.
 * @param bits    The number of bits.
 * @param layout  The layout of the bands.
 */
std::vector<TileComponents> shortenTiles(std::vector<TileComponents> tiles, int bits,
                                         BandLayout layout) {
    const auto small = static_cast<std::size_t>(bandsOf(layout)[kSmallBand].start);
    for (TileComponents& tile : tiles) {
        for (Component& values : tile) {
            for (std::size_t i = 0; i < values.size(); ++i) {
                values[i] = static_cast<std::int16_t>(shorten(values[i], bits, i >= small) *
                                                      (1 << bits));
            }
        }
    }
    return tiles;
}

/**
 * Remove the lowest bits of a component, and write its values.
 * @param values  The values of the bands.
 * @param bits    The number of bits.
 * @param layout  The layout of the bands.
 * @param mode    The type of the data.
 */
Bytes encodeComponent(Component values, int bits, BandLayout layout, RunLengthMode mode) {
    const auto small = static_cast<std::size_t>(bandsOf(layout)[kSmallBand].start);
    int before = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        const int value = shorten(values[i], bits, i >= small);
        values[i] = static_cast<std::int16_t>(value - before);
        if (i >= small) before = value;
    }
    return encodeRunLengths(values, mode);
}

/** Writes values that were zero in all data before, as MS-RDPEGFX 3.1.8.1.5.2. */
struct NewValueWriter {
    BitWriter out;
    Adaptive runs;
    int zeros = 0;

    /**
     * Write a value.
     * @param value  The value.
     * @param bits   The number of bits that it can have.
     */
    void put(int value, int bits) {
        if (value == 0) {
            ++zeros;
            return;
        }
        finish(false);
        out.put(1, 1).put(static_cast<std::uint32_t>(zeros), runs.bits()).put(value < 0, 1);
        zeros = 0;
        runs.add(-6);
        const int size = std::abs(value);
        out.repeat(false, static_cast<std::size_t>(size - 1));
        if (size < (1 << bits) - 1) out.put(1, 1);
    }

    /**
     * Write the long runs of zeros.
     * @param all  True to write all zeros, at the end.
     */
    void finish(bool all) {
        for (; zeros >= 1 << runs.bits() || (all && zeros > 0); runs.add(4)) {
            zeros = std::max(zeros - (1 << runs.bits()), 0);
            out.put(0, 1);
        }
    }
};

}  // namespace

Bytes encodeRunLengths(const Component& values, RunLengthMode mode) {
    RunLengthWriter out;
    std::size_t last = values.size();
    while (last > 0 && values[last - 1] == 0) --last;
    for (std::size_t i = 0; i < last;) {
        if (out.runs.bits() > 0) {
            const std::size_t first = i;
            while (values[i] == 0) ++i;
            out.putRun(i - first, values[i]);
            ++i;
        } else if (mode == RunLengthMode::One) {
            const std::uint32_t code = codeOf(values[i++]);
            out.putCode(code);
            out.runs.add(code == 0 ? 3 : -3);
        } else {
            const std::uint32_t one = codeOf(values[i]);
            const std::uint32_t two = i + 1 < values.size() ? codeOf(values[i + 1]) : 0;
            i += 2;
            out.putCode(one + two);
            out.out.put(one, static_cast<int>(std::bit_width(one + two)));
            if (one != 0 && two != 0) out.runs.add(-6);
            if (one == 0 && two == 0) out.runs.add(6);
        }
    }
    // FreeRDP does not accept empty data, thus write one run of zeros.
    if (last == 0) out.out.put(0, 1);
    return out.out.data();
}

void splitBands(Component& values, BandLayout layout) {
    for (int level = 0; level < 3; ++level) {
        const auto& bands = bandsOf(layout);
        const Band* const band = &bands[static_cast<std::size_t>(3 * level)];
        const int high = band[2].count == 0 ? 0 : [&] {
            int root = 1;
            while (root * root < band[2].count) ++root;
            return root;
        }();
        const int low = band[0].count / high;
        const int size = low + high;
        std::int16_t* const first = values.data() + band[0].start;
        std::vector<std::vector<int>> rows(static_cast<std::size_t>(size));
        for (int y = 0; y < size; ++y) {
            rows[static_cast<std::size_t>(y)].assign(first + y * size, first + (y + 1) * size);
        }
        for (std::size_t x = 0; x < rows.size(); ++x) {
            std::vector<int> column;
            for (const auto& row : rows) column.push_back(row[x]);
            column = splitLine(column, low, layout);
            for (std::size_t y = 0; y < rows.size(); ++y) rows[y][x] = column[y];
        }
        std::int16_t* out = first;
        /** Copy a part of the rows to the next band. */
        const auto copy = [&](int top, int left, int height, int width) {
            for (int y = top; y < top + height; ++y) {
                for (int x = left; x < left + width; ++x) {
                    *out++ = static_cast<std::int16_t>(
                        rows[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)]);
                }
            }
        };
        for (auto& row : rows) row = splitLine(row, low, layout);
        copy(0, low, low, high);
        copy(low, 0, high, low);
        copy(low, low, high, high);
        copy(0, 0, low, low);
    }
}

TileComponents makeComponents(const Framebuffer& picture, Point position) {
    TileComponents result{};
    const Size size = picture.size();
    for (int y = 0; y < kTileSize; ++y) {
        const Pixel* const row = picture.row(std::min(position.y + y, size.height - 1));
        for (int x = 0; x < kTileSize; ++x) {
            const Pixel pixel = row[std::min(position.x + x, size.width - 1)];
            const double red = pixel >> 16 & 0xFF, green = pixel >> 8 & 0xFF, blue = pixel & 0xFF;
            const double bright = 0.299 * red + 0.587 * green + 0.114 * blue;
            const auto i = static_cast<std::size_t>(y * kTileSize + x);
            /** Keep 5 bits after the point. */
            const auto fix = [](double value) { return static_cast<std::int16_t>(value * 32); };
            result[0][i] = fix(bright - 128);
            result[1][i] = fix((blue - bright) / 1.772);
            result[2][i] = fix((red - bright) / 1.402);
        }
    }
    return result;
}

Bytes ProgressiveEncoder::start(const Framebuffer& picture, int missing) {
    size_ = picture.size();
    tiles_ = splitPicture(picture, layout_);
    reference_ = shortenTiles(tiles_, step_ - 1, layout_);
    return writeFirst(missing, false);
}

Bytes ProgressiveEncoder::change(const Framebuffer& picture, int missing) {
    const std::vector<TileComponents> now =
        shortenTiles(splitPicture(picture, layout_), step_ - 1, layout_);
    for (std::size_t i = 0; i < now.size(); ++i) {
        for (std::size_t c = 0; c < now[i].size(); ++c) {
            std::transform(now[i][c].begin(), now[i][c].end(), reference_[i][c].begin(),
                           tiles_[i][c].begin(),
                           [](int a, int b) { return static_cast<std::int16_t>(a - b); });
        }
    }
    reference_ = now;
    return writeFirst(missing, true);
}

Bytes ProgressiveEncoder::writeFirst(int missing, bool difference) {
    missing_ = missing;
    std::vector<Bytes> tiles;
    for (std::size_t i = 0; i < tiles_.size(); ++i) {
        const auto columns = static_cast<std::size_t>(tileCount(size_).width);
        PduWriter tile;
        tile.zeros(3).le16(static_cast<std::uint32_t>(i % columns));
        tile.le16(static_cast<std::uint32_t>(i / columns)).u8(difference);
        if (missing > 0) tile.u8(0);
        PduWriter contents;
        for (const Component& values : tiles_[i]) {
            const Bytes data =
                encodeComponent(values, step_ + missing - 1, layout_, RunLengthMode::One);
            tile.le16(static_cast<std::uint32_t>(data.size()));
            contents.add(data);
        }
        tile.le16(0).add(contents.data());
        tiles.emplace_back(tile.data().begin(), tile.data().end());
    }
    return wrap(missing > 0 ? 0xCCC6 : 0xCCC5, tiles, missing);
}

Bytes ProgressiveEncoder::upgrade(int missing) {
    const int count = missing_ - missing;
    const int had = step_ + missing_ - 1;
    const int has = step_ + missing - 1;
    const auto small = static_cast<std::size_t>(bandsOf(layout_)[kSmallBand].start);
    std::vector<Bytes> tiles;
    for (std::size_t i = 0; i < tiles_.size(); ++i) {
        const auto columns = static_cast<std::size_t>(tileCount(size_).width);
        PduWriter tile;
        tile.zeros(3).le16(static_cast<std::uint32_t>(i % columns));
        tile.le16(static_cast<std::uint32_t>(i / columns)).u8(missing == 0 ? 0xFF : 0);
        PduWriter contents;
        for (const Component& values : tiles_[i]) {
            NewValueWriter newValues;
            BitWriter bits;
            for (std::size_t n = 0; n < values.size(); ++n) {
                const int value = shorten(values[n], has, n >= small);
                if (n >= small || shorten(values[n], had, false) != 0) {
                    const int size = n >= small ? value : std::abs(value);
                    bits.put(static_cast<std::uint32_t>(size) & ((1U << count) - 1), count);
                } else {
                    newValues.put(value, count);
                }
            }
            newValues.finish(true);
            for (const Bytes* const data : {&newValues.out.data(), &bits.data()}) {
                tile.le16(static_cast<std::uint32_t>(data->size()));
                contents.add(*data);
            }
        }
        tile.add(contents.data());
        tiles.emplace_back(tile.data().begin(), tile.data().end());
    }
    missing_ = missing;
    return wrap(0xCCC7, tiles, missing);
}

Bytes ProgressiveEncoder::wrap(std::uint16_t type, const std::vector<Bytes>& tiles,
                               int missing) const {
    PduWriter blocks;
    for (const Bytes& tile : tiles) addBlock(blocks, type, PduWriter().add(tile));
    PduWriter region;
    region.add({kTileSize}).le16(1).u8(1).u8(missing > 0 ? 1 : 0);
    region.u8(layout_ == BandLayout::Extended ? 1 : 0);
    region.le16(static_cast<std::uint32_t>(tiles.size()));
    region.le32(static_cast<std::uint32_t>(blocks.size())).zeros(4);
    region.le16(static_cast<std::uint32_t>(size_.width));
    region.le16(static_cast<std::uint32_t>(size_.height));
    putBandNumbers(region, step_);
    if (missing > 0) {
        region.u8(50);
        for (int i = 0; i < 3; ++i) putBandNumbers(region, missing);
    }
    region.add(blocks.data());
    PduWriter out;
    addBlock(out, 0xCCC0, PduWriter().le32(0xCACCACCA).le16(0x0100));
    addBlock(out, 0xCCC3, PduWriter().add({0, kTileSize, 0, 1}));
    addBlock(out, 0xCCC1, PduWriter().le32(0).le16(1));
    addBlock(out, 0xCCC4, region);
    addBlock(out, 0xCCC2, PduWriter());
    return {out.data().begin(), out.data().end()};
}

Bytes encodeRemoteFx(const Framebuffer& picture, RunLengthMode mode, int step) {
    const std::uint32_t entropy = mode == RunLengthMode::One ? 1 : 4;
    const Size size = picture.size();
    const int columns = tileCount(size).width;
    const std::vector<TileComponents> tiles = splitPicture(picture, BandLayout::Usual);
    PduWriter blocks;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        PduWriter tile, contents;
        tile.zeros(3).le16(static_cast<std::uint32_t>(static_cast<int>(i) % columns));
        tile.le16(static_cast<std::uint32_t>(static_cast<int>(i) / columns));
        for (const Component& values : tiles[i]) {
            const Bytes data = encodeComponent(values, step - 1, BandLayout::Usual, mode);
            tile.le16(static_cast<std::uint32_t>(data.size()));
            contents.add(data);
        }
        addBlock(blocks, 0xCAC3, tile.add(contents.data()));
    }
    PduWriter region;
    region.add({1, 0, 1}).le16(1).zeros(4).le16(static_cast<std::uint32_t>(size.width));
    region.le16(static_cast<std::uint32_t>(size.height)).le16(0xCAC1).le16(1);
    PduWriter set;
    set.add({1, 0}).le16(0xCAC2).le16(0).le16(1 | 1 << 4 | 1 << 6 | entropy << 10 | 1 << 14);
    set.add({1, kTileSize}).le16(static_cast<std::uint32_t>(tiles.size()));
    set.le32(static_cast<std::uint32_t>(blocks.size()));
    putBandNumbers(set, step);
    set.add(blocks.data());
    PduWriter out;
    addBlock(out, 0xCCC0, PduWriter().le32(0xCACCACCA).le16(0x0100));
    addBlock(out, 0xCCC1, PduWriter().add({1, 1, 0, 1}));
    addBlock(out, 0xCCC2, PduWriter().add({1, 0}).le16(64).le16(64));
    addBlock(out, 0xCCC3, PduWriter().add({1, 0xFF, 0}).le16(64).le16(1 << 3 | 1 << 5 | entropy << 9 | 1 << 13));
    addBlock(out, 0xCCC4, PduWriter().add({1, 0}).le32(0).le16(1));
    addBlock(out, 0xCCC6, region);
    addBlock(out, 0xCCC7, set);
    addBlock(out, 0xCCC5, PduWriter().add({1, 0}));
    return {out.data().begin(), out.data().end()};
}

}  // namespace solidvnc::test
