// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "progressive.h"

#include "bit_reader.h"
#include "tiles.h"

namespace solidvnc::rdp {
namespace {

/** The types of the blocks (MS-RDPEGFX 2.2.4.2.1). */
enum class Block : std::uint16_t {
    Region = 0xCCC4,
    SimpleTile = 0xCCC5,
    FirstTile = 0xCCC6,
    UpgradeTile = 0xCCC7,
};

/** The bits that the server removed from each band of the three components. */
using Quality = std::array<BandNumbers, 3>;

// The small version of the picture is the first band, and the smallest details are the last ones.
constexpr std::array<std::uint8_t, kBands> kBandOrder{9, 6, 7, 8, 3, 4, 5, 0, 1, 2};

/**
 * Add the bits that the data never has and the bits that come later.
 * @param step     The first number.
 * @param quality  The second number.
 */
std::uint8_t missingBits(int step, int quality) {
    if (step + quality > 15) failTile();  // A value has only 16 bits.
    return static_cast<std::uint8_t>(step + quality);
}

/** Reads the values that were zero in all data before (MS-RDPEGFX 3.1.8.1.5.2). */
class NewValueReader {
public:
    /**
     * Prepare the reader.
     * @param data  The data.
     */
    explicit NewValueReader(ByteView data) : in_(data) {}

    /**
     * Read a value.
     * @param bits  The number of bits that the value can have.
     */
    int read(int bits) {
        if (zeros_ == 0 && !valueIsNext_) readRun();
        if (zeros_ > 0) {
            --zeros_;
            return 0;
        }
        valueIsNext_ = false;
        const bool negative = in_.take(1) != 0;
        run_ = std::max(run_ - 6, 0);
        const int largest = (1 << bits) - 1;
        int size = 1;
        while (size < largest && in_.left() > 0 && in_.take(1) == 0) ++size;
        return negative ? -size : size;
    }

private:
    /** Read the number of zeros before the next value. */
    void readRun() {
        const int bits = run_ >> 3;
        if (in_.left() <= 0) {
            zeros_ = kTileValues;  // The data is too short, thus all other values are zero.
        } else if (in_.take(1) == 0) {
            zeros_ = 1 << bits;
            run_ = std::min(run_ + 4, 80);
        } else {
            zeros_ = static_cast<int>(in_.take(bits));
            valueIsNext_ = true;
        }
    }

    BitReader in_;
    int run_ = 8;    ///< A larger number makes the runs of zeros longer.
    int zeros_ = 0;  ///< The zeros that are left.
    bool valueIsNext_ = false;  ///< After the zeros there is a different value.
};

}  // namespace

/** The values that all tiles of a region use. */
struct ProgressiveDecoder::Region {
    BandLayout layout = BandLayout::Usual;
    std::vector<BandNumbers> steps;   ///< The bits that the data never has.
    std::vector<Quality> qualities;   ///< The bits that come with a later quality.

    /**
     * Get the missing bits of a quality.
     * @param index  The index. 255 is the full quality.
     */
    Quality quality(std::uint8_t index) const {
        if (index == 0xFF) return {};
        if (index >= qualities.size()) failTile();
        return qualities[index];
    }
};

/** The part that all tiles have. */
struct ProgressiveDecoder::TileHeader {
    Quality steps;
    Point position;
    std::unique_ptr<Tile>* tile = nullptr;
};

void ProgressiveDecoder::draw(ByteView data, const Rect&, Framebuffer& surface,
                              std::vector<Rect>& damage) {
    const Size screen = surface.size();
    const Size size{(screen.width + kTileSize - 1) / kTileSize,
                    (screen.height + kTileSize - 1) / kTileSize};
    if (size != size_) {
        size_ = size;
        tiles_.clear();
        tileCount_ = 0;
        tiles_.resize(static_cast<std::size_t>(size.area()));
    }
    // The blocks for the start, the settings and the frames have no important data.
    for (PduReader in(data); in.left() > 0;) {
        PduReader block(ByteView{});
        const auto type = static_cast<Block>(readBlock(in, block));
        if (type == Block::Region) useRegion(block, surface, damage);
    }
}

void ProgressiveDecoder::useRegion(PduReader in, Framebuffer& surface, std::vector<Rect>& damage) {
    constexpr int kExtended = 1;
    Region region;
    if (in.u8() != kTileSize) failTile();
    const int areaCount = in.u16();
    const int stepCount = in.u8();
    const int qualityCount = in.u8();
    if (in.u8() & kExtended) region.layout = BandLayout::Extended;
    const int tileCount = in.u16();
    in.skip(4);
    const std::vector<Rect> areas =
        readAreas(in, areaCount, {0, 0, surface.size().width, surface.size().height});
    for (int i = 0; i < stepCount; ++i) region.steps.push_back(readBandNumbers(in, kBandOrder));
    for (int i = 0; i < qualityCount; ++i) {
        in.skip(1);  // The quality in percent.
        Quality quality;
        for (BandNumbers& component : quality) component = readBandNumbers(in, kBandOrder);
        region.qualities.push_back(quality);
    }
    for (int i = 0; i < tileCount; ++i) {
        PduReader block(ByteView{});
        const auto type = static_cast<Block>(readBlock(in, block));
        Point position;
        switch (type) {
            case Block::SimpleTile: position = readFirst(region, block, true); break;
            case Block::FirstTile: position = readFirst(region, block, false); break;
            case Block::UpgradeTile: position = readUpgrade(region, block); break;
            default: failTile();
        }
        const Tile& tile = *tiles_[index(position)];
        for (std::size_t c = 0; c < components_.size(); ++c) {
            components_[c] = tile.components[c].values;
            joinBands(components_[c], region.layout);
        }
        makePixels(components_, pixels_);
        drawTile(pixels_, {position.x * kTileSize, position.y * kTileSize}, areas, surface, damage);
    }
}

ProgressiveDecoder::TileHeader ProgressiveDecoder::readHeader(const Region& region, PduReader& in) {
    TileHeader header;
    for (BandNumbers& steps : header.steps) {
        const std::uint8_t number = in.u8();
        if (number >= region.steps.size()) failTile();
        steps = region.steps[number];
    }
    header.position.x = in.u16();
    header.position.y = in.u16();
    if (header.position.x >= size_.width || header.position.y >= size_.height) failTile();
    header.tile = &tiles_[index(header.position)];
    return header;
}

Point ProgressiveDecoder::readFirst(const Region& region, PduReader in, bool simple) {
    constexpr int kDifference = 1;  ///< The values are a difference from the tile before.
    const TileHeader header = readHeader(region, in);
    const bool difference = (in.u8() & kDifference) != 0;
    const Quality quality = simple ? Quality{} : region.quality(in.u8());
    std::array<std::size_t, 3> sizes;
    for (std::size_t& size : sizes) size = in.u16();
    in.skip(2);  // The size of data at the end, which has no use.
    if (!*header.tile) {
        *header.tile = std::make_unique<Tile>();
        ++tileCount_;
    }
    for (std::size_t c = 0; c < sizes.size(); ++c) {
        ComponentState& state = (*header.tile)->components[c];
        decodeRunLengths(in.take(sizes[c]), RunLengthMode::One, buffer_);
        std::transform(buffer_.begin(), buffer_.end(), state.signs.begin(),
                       [](int value) { return static_cast<std::int8_t>((value > 0) - (value < 0)); });
        addDifferences(buffer_, region.layout);
        if (!difference) state.values.fill(0);
        for (std::size_t b = 0; b < kBands; ++b) {
            state.missing[b] = missingBits(header.steps[c][b], quality[c][b]);
            const int shift = std::max(state.missing[b] - 1, 0);
            const Band& band = bandsOf(region.layout)[b];
            for (int i = band.start; i < band.start + band.count; ++i) {
                const auto at = static_cast<std::size_t>(i);
                state.values[at] = static_cast<std::int16_t>(state.values[at] + (buffer_[at] << shift));
            }
        }
    }
    return header.position;
}

Point ProgressiveDecoder::readUpgrade(const Region& region, PduReader in) {
    const TileHeader header = readHeader(region, in);
    const Quality quality = region.quality(in.u8());
    std::array<std::size_t, 6> sizes;  // The new values and the other bits of each component.
    for (std::size_t& size : sizes) size = in.u16();
    if (!*header.tile) failTile();
    for (std::size_t c = 0; c < 3; ++c) {
        ComponentState& state = (*header.tile)->components[c];
        NewValueReader newValues(in.take(sizes[2 * c]));
        BitReader bits(in.take(sizes[2 * c + 1]));
        for (std::size_t b = 0; b < kBands; ++b) {
            const int missing = missingBits(header.steps[c][b], quality[c][b]);
            const int count = state.missing[b] - missing;
            if (count < 0) failTile();
            if (count == 0) continue;
            state.missing[b] = static_cast<std::uint8_t>(missing);
            const int shift = std::max(missing - 1, 0);
            const Band& band = bandsOf(region.layout)[b];
            for (int i = band.start; i < band.start + band.count; ++i) {
                const auto at = static_cast<std::size_t>(i);
                std::int8_t& sign = state.signs[at];
                int change = 0;
                if (b == kSmallBand || sign > 0) {
                    change = static_cast<int>(bits.take(count));
                } else if (sign < 0) {
                    change = -static_cast<int>(bits.take(count));
                } else {
                    change = newValues.read(count);
                    sign = static_cast<std::int8_t>((change > 0) - (change < 0));
                }
                state.values[at] = static_cast<std::int16_t>(state.values[at] + change * (1 << shift));
            }
        }
    }
    return header.position;
}

}  // namespace solidvnc::rdp
