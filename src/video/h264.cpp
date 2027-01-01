// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "h264.h"

#include <algorithm>

namespace solidvnc::video {
namespace {

/** The data has less bits than its contents tell. */
struct EndOfBits {};

/** Reads the bits of a unit, with the most important bit first. */
class BitReader {
public:
    /**
     * Start to read.
     * @param data  The data of a unit, after its first byte.
     */
    explicit BitReader(std::span<const std::uint8_t> data) : data_(data) {}

    /**
     * Read a number.
     * @param count  The number of bits, from 0 to 32.
     */
    std::uint32_t bits(int count) {
        std::uint32_t value = 0;
        for (; count > 0; --count) value = value << 1 | bit();
        return value;
    }

    /** Read a number with a variable length (ue). */
    std::uint32_t number() {
        int zeros = 0;
        while (bit() == 0) {
            if (++zeros == 32) throw EndOfBits{};
        }
        return (std::uint32_t{1} << zeros) - 1 + bits(zeros);
    }

    /** Read a number with a variable length and a sign (se). */
    std::int64_t signedNumber() {
        const std::int64_t value = number();
        return value % 2 != 0 ? (value + 1) / 2 : -(value / 2);
    }

private:
    /** Read one bit. */
    std::uint32_t bit() {
        if (left_ == 0) {
            // The encoder puts a 3 after two zeros, so that no start code is in the data.
            if (zeros_ == 2 && position_ < data_.size() && data_[position_] == 3) {
                ++position_;
                zeros_ = 0;
            }
            if (position_ == data_.size()) throw EndOfBits{};
            byte_ = data_[position_++];
            zeros_ = byte_ == 0 ? zeros_ + 1 : 0;
            left_ = 8;
        }
        return byte_ >> --left_ & 1U;
    }

    std::span<const std::uint8_t> data_;
    std::size_t position_ = 0;
    std::uint32_t byte_ = 0;
    int left_ = 0;
    int zeros_ = 0;
};

/**
 * Skip a table of factors.
 * @param reader  The data.
 * @param count   The number of factors.
 */
void skipFactors(BitReader& reader, int count) {
    std::int64_t next = 8;
    for (int i = 0; i < count && next != 0; ++i) next = (next + reader.signedNumber()) & 255;
}

/**
 * Tell if a profile has the values for the color format.
 * @param profile  The number of the profile.
 */
bool hasColorFormat(std::uint32_t profile) {
    constexpr std::uint32_t kProfiles[] = {100, 110, 122, 244, 44, 83, 86, 118, 128, 138, 139, 134, 135};
    return std::ranges::find(kProfiles, profile) != std::end(kProfiles);
}

/**
 * Read the rule for the colors.
 * @param reader  The data. The next bit is the start of the optional values (VUI).
 * @param size    The size of the video.
 */
ColorRule readColors(BitReader& reader, Size size) {
    ColorRule colors = usualColors(size);
    if (reader.bits(1) == 0) return colors;
    constexpr std::uint32_t kOwnShape = 255;
    if (reader.bits(1) != 0 && reader.bits(8) == kOwnShape) reader.bits(32);
    if (reader.bits(1) != 0) reader.bits(1);
    if (reader.bits(1) == 0) return colors;
    reader.bits(3);
    colors.fullRange = reader.bits(1) != 0;
    if (reader.bits(1) == 0) return colors;
    reader.bits(16);
    const std::uint32_t matrix = reader.bits(8);
    if (matrix == 1) colors.matrix = ColorMatrix::Bt709;
    if (matrix == 5 || matrix == 6) colors.matrix = ColorMatrix::Bt601;
    return colors;
}

/**
 * Read a sequence unit.
 * @param reader  The data after the first byte of the unit.
 */
std::optional<Sequence> readValues(BitReader reader) {
    const std::uint32_t profile = reader.bits(8);
    reader.bits(16);  // The limits and the level.
    reader.number();
    std::uint32_t color = 1;
    if (hasColorFormat(profile)) {
        color = reader.number();
        if (color > 3) return std::nullopt;
        if (color == 3 && reader.bits(1) != 0) color = 0;  // The colors are separate pictures.
        reader.number();
        reader.number();
        reader.bits(1);
        if (reader.bits(1) != 0) {
            const int tables = color == 3 ? 12 : 8;
            for (int i = 0; i < tables; ++i) {
                if (reader.bits(1) != 0) skipFactors(reader, i < 6 ? 16 : 64);
            }
        }
    }
    reader.number();
    const std::uint32_t order = reader.number();
    if (order == 0) {
        reader.number();
    } else if (order == 1) {
        reader.bits(1);
        reader.signedNumber();
        reader.signedNumber();
        const std::uint32_t count = reader.number();
        if (count > 255) return std::nullopt;
        for (std::uint32_t i = 0; i < count; ++i) reader.signedNumber();
    }
    reader.number();
    reader.bits(1);
    const std::int64_t columns = std::int64_t{reader.number()} + 1;
    const std::int64_t rows = std::int64_t{reader.number()} + 1;
    const std::uint32_t framesOnly = reader.bits(1);
    if (framesOnly == 0) reader.bits(1);
    reader.bits(1);
    std::int64_t width = columns * 16;
    std::int64_t height = rows * 16 * (2 - framesOnly);
    if (reader.bits(1) != 0) {
        const int stepX = color == 1 || color == 2 ? 2 : 1;
        const int stepY = (color == 1 ? 2 : 1) * static_cast<int>(2 - framesOnly);
        const std::int64_t left = reader.number(), right = reader.number();
        const std::int64_t top = reader.number(), bottom = reader.number();
        width -= (left + right) * stepX;
        height -= (top + bottom) * stepY;
    }
    constexpr std::int64_t kMaxSide = 16384;
    if (width < 1 || height < 1 || width > kMaxSide || height > kMaxSide) return std::nullopt;
    const Size size{static_cast<int>(width), static_cast<int>(height)};
    return Sequence{size, readColors(reader, size)};
}

}  // namespace

std::vector<Unit> units(std::span<const std::uint8_t> data) {
    std::vector<Unit> list;
    std::size_t start = 0;  // The start code of the current unit.
    std::size_t first = 0;  // The first byte of the current unit, or 0 before the first unit.
    const auto finish = [&](std::size_t end) {
        if (first == 0 || first >= end) return;
        list.push_back({static_cast<UnitType>(data[first] & 31), data.subspan(start, end - start),
                        data.subspan(first, end - first)});
    };
    for (std::size_t i = 0; i + 3 <= data.size();) {
        if (data[i + 2] > 1) {
            i += 3;
        } else if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            const std::size_t code = i > 0 && data[i - 1] == 0 ? i - 1 : i;
            finish(code);
            start = code;
            first = i += 3;
        } else {
            ++i;
        }
    }
    finish(data.size());
    return list;
}

std::vector<std::span<const std::uint8_t>> frames(std::span<const std::uint8_t> data) {
    std::vector<std::span<const std::uint8_t>> list;
    const std::vector<Unit> all = units(data);
    const std::uint8_t* start = nullptr;
    bool pixels = false;
    for (const Unit& unit : all) {
        // The first bit after the type is 1 if the part starts at the first block (ue of 0).
        const bool next = !unit.hasPixels() || (unit.data.size() > 1 && unit.data[1] >> 7 != 0);
        if (pixels && next) {
            list.emplace_back(start, unit.withCode.data());
            start = nullptr;
            pixels = false;
        }
        if (start == nullptr) start = unit.withCode.data();
        pixels = pixels || unit.hasPixels();
    }
    if (pixels) list.emplace_back(start, data.data() + data.size());
    return list;
}

std::optional<Sequence> readSequence(std::span<const std::uint8_t> unit) {
    if (unit.empty()) return std::nullopt;
    try {
        return readValues(BitReader(unit.subspan(1)));
    } catch (const EndOfBits&) {
        return std::nullopt;
    }
}

}  // namespace solidvnc::video
