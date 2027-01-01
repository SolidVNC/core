// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "remote_fx.h"

#include "tiles.h"

namespace solidvnc::rdp {
namespace {

/** The types of the blocks (MS-RDPRFX 2.2.2.1.1 and 2.2.2.1.2). */
enum class Block : std::uint16_t {
    Region = 0xCCC6,
    TileSet = 0xCCC7,
    Tile = 0xCAC3,
};

// The sequence is different from that of progressive RemoteFX.
constexpr std::array<std::uint8_t, kBands> kBandOrder{9, 7, 6, 8, 4, 3, 5, 1, 0, 2};

}  // namespace

void RemoteFxDecoder::draw(ByteView data, const Rect& area, Framebuffer& surface,
                           std::vector<Rect>& damage) {
    std::vector<Rect> areas;
    // The blocks for the start, the settings and the frames have no important data.
    for (PduReader in(data); in.left() > 0;) {
        PduReader block(ByteView{});
        const auto type = static_cast<Block>(readBlock(in, block));
        if (type == Block::Region) {
            block.skip(2 + 1);  // The codec, the channel and the type of the region.
            const int count = block.u16();
            areas = readAreas(block, count, area);
            if (count == 0) areas.push_back(area);
        } else if (type == Block::TileSet) {
            block.skip(2);
            useTiles(block, {area.x, area.y}, areas, surface, damage);
        }
    }
}

void RemoteFxDecoder::useTiles(PduReader in, Point origin, const std::vector<Rect>& areas,
                               Framebuffer& surface, std::vector<Rect>& damage) {
    constexpr int kModeThree = 4;
    in.skip(2 + 2);
    const auto mode = (in.u16() >> 10 & 15) == kModeThree ? RunLengthMode::Three : RunLengthMode::One;
    const int stepCount = in.u8();
    if (in.u8() != kTileSize) failTile();
    const int tileCount = in.u16();
    in.skip(4);
    std::vector<BandNumbers> steps;
    for (int i = 0; i < stepCount; ++i) steps.push_back(readBandNumbers(in, kBandOrder));
    for (int i = 0; i < tileCount; ++i) {
        PduReader tile(ByteView{});
        if (static_cast<Block>(readBlock(in, tile)) != Block::Tile) failTile();
        const ByteView numbers = tile.take(components_.size());
        Point corner = origin;
        corner.x += tile.u16() * kTileSize;
        corner.y += tile.u16() * kTileSize;
        std::array<std::size_t, 3> sizes;
        for (std::size_t& size : sizes) size = tile.u16();
        for (std::size_t c = 0; c < components_.size(); ++c) {
            if (numbers[c] >= steps.size()) failTile();
            Component& values = components_[c];
            decodeRunLengths(tile.take(sizes[c]), mode, values);
            addDifferences(values, BandLayout::Usual);
            for (std::size_t b = 0; b < kBands; ++b) {
                const Band& band = bandsOf(BandLayout::Usual)[b];
                const int shift = std::max(steps[numbers[c]][b] - 1, 0);
                for (int n = band.start; n < band.start + band.count; ++n) {
                    std::int16_t& value = values[static_cast<std::size_t>(n)];
                    value = static_cast<std::int16_t>(value << shift);
                }
            }
            joinBands(values, BandLayout::Usual);
        }
        makePixels(components_, pixels_);
        drawTile(pixels_, corner, areas, surface, damage);
    }
}

}  // namespace solidvnc::rdp
