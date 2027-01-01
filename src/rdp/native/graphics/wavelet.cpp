// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "wavelet.h"

#include "bit_reader.h"

namespace solidvnc::rdp {
namespace {

constexpr int kLevels = 3;

/** The size of the low and the high half at each level. */
struct Halves {
    int low;
    int high;
};

/**
 * Get the halves of a level.
 * @param layout  The layout.
 * @param level   0 for the smallest details.
 */
constexpr Halves halvesOf(BandLayout layout, int level) {
    const int half = kTileSize / 2 >> level;
    return layout == BandLayout::Usual ? Halves{half, half} : Halves{half + 1, level == 0 ? half - 1 : half};
}

/**
 * Make the list of the bands.
 * @param layout  The layout.
 */
constexpr std::array<Band, kBands> makeBands(BandLayout layout) {
    std::array<Band, kBands> bands{};
    int start = 0;
    std::size_t next = 0;
    /** Add a band. */
    const auto add = [&](int count) {
        bands[next++] = {start, count};
        start += count;
    };
    for (int level = 0; level < kLevels; ++level) {
        const auto [low, high] = halvesOf(layout, level);
        add(high * low);
        add(low * high);
        add(high * high);
    }
    const int low = halvesOf(layout, kLevels - 1).low;
    add(low * low);
    return bands;
}

constexpr auto kUsualBands = makeBands(BandLayout::Usual);
constexpr auto kExtendedBands = makeBands(BandLayout::Extended);
static_assert(kUsualBands[kSmallBand].start + kUsualBands[kSmallBand].count == kTileValues);
static_assert(kExtendedBands[kSmallBand].start + kExtendedBands[kSmallBand].count == kTileValues);

/** A parameter of the codes that changes with the data. Its highest bits are a number of bits. */
class Adaptive {
public:
    /** Get the number of bits. */
    int bits() const noexcept { return value_ >> 3; }

    /**
     * Change the parameter.
     * @param change  The change.
     */
    void add(int change) noexcept { value_ = std::clamp(value_ + change, 0, 80); }

private:
    int value_ = 8;
};

/** Decodes the values of one component. */
class RunLengthReader {
public:
    /**
     * Prepare the decoder.
     * @param data    The data.
     * @param values  Receives the values. They must be zero.
     */
    RunLengthReader(ByteView data, Component& values) : in_(data), values_(values) {}

    /**
     * Decode all values.
     * @param mode  The type of the data.
     */
    void decode(RunLengthMode mode) {
        while (in_.left() > 0 && next_ < values_.size()) {
            if (runs_.bits() > 0) {
                readRun();
            } else if (mode == RunLengthMode::One) {
                readOne();
            } else {
                readTwo();
            }
        }
    }

private:
    /** Read some zeros, and the different value after them. */
    void readRun() {
        // Each 0 bit is a run, and the runs become longer.
        std::size_t zeros = 0;
        while (in_.left() > 0 && in_.take(1) == 0) {
            zeros += std::size_t{1} << runs_.bits();
            runs_.add(4);
            if (zeros >= values_.size()) break;
        }
        zeros += in_.take(runs_.bits());
        next_ += std::min(zeros, values_.size() - next_);
        const bool negative = in_.take(1) != 0;
        const int size = static_cast<int>(readCode()) + 1;
        runs_.add(-6);
        // An incomplete value at the end is not a value.
        if (in_.left() >= 0) put(negative ? -size : size);
    }

    /** Read one value. */
    void readOne() {
        const std::uint32_t code = readCode();
        runs_.add(code == 0 ? 3 : -3);
        putCode(code);
    }

    /** Read two values that have one code for their sum. */
    void readTwo() {
        const std::uint32_t sum = readCode();
        const std::uint32_t first = std::min(in_.take(static_cast<int>(std::bit_width(sum))), sum);
        const std::uint32_t second = sum - first;
        if (first != 0 && second != 0) runs_.add(-6);
        if (first == 0 && second == 0) runs_.add(6);
        putCode(first);
        putCode(second);
    }

    /** Read a number. Its first part is a number of 1 bits. */
    std::uint32_t readCode() {
        const int ones = in_.run(true);
        const int bits = codes_.bits();
        const std::uint32_t code = static_cast<std::uint32_t>(ones) << bits | in_.take(bits);
        if (ones == 0) codes_.add(-2);
        if (ones > 1) codes_.add(ones);
        return code;
    }

    /**
     * Add a value. The lowest bit of its code is the sign.
     * @param code  The code.
     */
    void putCode(std::uint32_t code) {
        const int size = static_cast<int>((code + 1) / 2);
        put(code & 1 ? -size : size);
    }

    /**
     * Add a value.
     * @param value  The value.
     */
    void put(int value) {
        if (next_ < values_.size()) values_[next_++] = static_cast<std::int16_t>(value);
    }

    BitReader in_;
    Component& values_;
    std::size_t next_ = 0;
    Adaptive runs_;
    Adaptive codes_;
};

/** The values of one position in a group of lines. */
struct Position {
    std::int16_t* first;  ///< The value of the first line.
    int between;          ///< The distance between two lines.

    /**
     * Get the value of a line.
     * @param line  The line.
     */
    std::int16_t& operator[](int line) const { return first[line * between]; }
};

/** A group of lines. The function joinLines() handles the lines together. */
struct Lines {
    std::int16_t* first;  ///< The first value of the first line.
    int next;             ///< The distance to the next value of a line.
    int between;          ///< The distance between two lines.

    /**
     * Get a position of all lines.
     * @param position  The position.
     */
    Position at(int position) const { return {first + position * next, between}; }
};

/**
 * Join the low and the high half of some lines.
 * @param low     The low halves.
 * @param high    The high halves.
 * @param out     Receives the lines.
 * @param halves  The sizes of the two halves.
 * @param count   The number of lines.
 */
template <BandLayout layout>
void joinLines(const Lines& low, const Lines& high, const Lines& out, Halves halves, int count) {
    /** Get half of a sum. The two layouts round it differently. */
    const auto half = [](int sum, int round) {
        return layout == BandLayout::Usual ? (sum + round) >> 1 : sum / 2;
    };
    const int size = halves.low + halves.high;
    std::int16_t zero = 0;
    // The largest layout has a low value after the last pixel, and no high value for it.
    const bool hasMore = halves.low > halves.high + 1;
    /** Get the high values of a position. The lines are symmetrical at their ends. */
    const auto highAt = [&](int n) {
        if (hasMore && n == halves.high) return Position{&zero, 0};
        return high.at(std::clamp(n, 0, halves.high - 1));
    };
    // First the even positions, which need only the two halves.
    for (int n = 0; 2 * n < size; ++n) {
        const Position l = low.at(n), before = highAt(n - 1), after = highAt(n), to = out.at(2 * n);
        for (int i = 0; i < count; ++i) {
            to[i] = static_cast<std::int16_t>(l[i] - half(before[i] + after[i], 1));
        }
    }
    // Then the odd positions, between them.
    for (int n = 0; 2 * n + 1 < size; ++n) {
        const Position h = highAt(n), before = out.at(2 * n), to = out.at(2 * n + 1);
        const Position after = 2 * n + 2 < size ? out.at(2 * n + 2)
                               : hasMore        ? low.at(n + 1)
                                                : before;
        for (int i = 0; i < count; ++i) {
            to[i] = static_cast<std::int16_t>(2 * h[i] + half(before[i] + after[i], 0));
        }
    }
}

/**
 * Join the bands of all levels.
 * @param values  The values of the bands, and then the pixels.
 */
template <BandLayout layout>
void joinAll(Component& values) {
    constexpr auto& bands = layout == BandLayout::Usual ? kUsualBands : kExtendedBands;
    Component rows;
    for (int level = kLevels - 1; level >= 0; --level) {
        const Halves halves = halvesOf(layout, level);
        const auto [low, high] = halves;
        const int size = low + high;
        std::int16_t* const band = values.data() + bands[static_cast<std::size_t>(3 * level)].start;
        std::int16_t* const mixed = band + high * low;
        std::int16_t* const highest = mixed + low * high;
        std::int16_t* const smaller = highest + high * high;
        std::int16_t* const highRows = rows.data() + low * size;
        joinLines<layout>({smaller, 1, low}, {band, 1, high}, {rows.data(), 1, size}, halves, low);
        joinLines<layout>({mixed, 1, low}, {highest, 1, high}, {highRows, 1, size}, halves, high);
        joinLines<layout>({rows.data(), size, 1}, {highRows, size, 1}, {band, size, 1}, halves, size);
    }
}

}  // namespace

const std::array<Band, kBands>& bandsOf(BandLayout layout) {
    return layout == BandLayout::Usual ? kUsualBands : kExtendedBands;
}

void decodeRunLengths(ByteView data, RunLengthMode mode, Component& values) {
    values.fill(0);
    RunLengthReader(data, values).decode(mode);
}

void addDifferences(Component& values, BandLayout layout) {
    const Band& band = bandsOf(layout)[kSmallBand];
    for (std::size_t i = static_cast<std::size_t>(band.start) + 1; i < values.size(); ++i) {
        values[i] = static_cast<std::int16_t>(values[i] + values[i - 1]);
    }
}

void joinBands(Component& values, BandLayout layout) {
    if (layout == BandLayout::Usual) {
        joinAll<BandLayout::Usual>(values);
    } else {
        joinAll<BandLayout::Extended>(values);
    }
}

void makePixels(const TileComponents& components, TilePixels& pixels) {
    // The components have 5 bits after the point, and the numbers below 16.
    constexpr int kPoint = 21;
    constexpr std::int32_t kMiddle = 128 << 5;  ///< A brightness of 0 is the middle one.
    constexpr std::int32_t kRedOfRed = 91916;       // 1.402525
    constexpr std::int32_t kGreenOfRed = 46819;     // 0.714401
    constexpr std::int32_t kGreenOfBlue = 22527;    // 0.343730
    constexpr std::int32_t kBlueOfBlue = 115992;    // 1.769905
    const auto& [bright, blue, red] = components;
    /** Remove the bits after the point, and keep the value in 8 bits. */
    const auto finish = [](std::int32_t value) {
        return static_cast<Pixel>(std::clamp(value >> kPoint, 0, 255));
    };
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        // The limits prevent an overflow with incorrect data. Correct values are smaller.
        const std::int32_t y = (std::clamp<std::int32_t>(bright[i], -8192, 8191) + kMiddle) * 65536;
        const std::int32_t cb = std::clamp<std::int32_t>(blue[i], -4096, 4095);
        const std::int32_t cr = std::clamp<std::int32_t>(red[i], -4096, 4095);
        pixels[i] = finish(y + cr * kRedOfRed) << 16 |
                    finish(y - cb * kGreenOfBlue - cr * kGreenOfRed) << 8 |
                    finish(y + cb * kBlueOfBlue);
    }
}

}  // namespace solidvnc::rdp
