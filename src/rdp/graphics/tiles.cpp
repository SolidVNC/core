// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "tiles.h"

namespace solidvnc::rdp {

void failTile() { throw ProtocolError("A RemoteFX picture of the RDP server is not correct."); }

std::uint16_t readBlock(PduReader& in, PduReader& contents) {
    constexpr std::size_t kHeader = 6;
    const std::uint16_t type = in.u16();
    const std::size_t length = in.u32();
    if (length < kHeader) failTile();
    contents = in.part(length - kHeader);
    return type;
}

BandNumbers readBandNumbers(PduReader& in, const std::array<std::uint8_t, kBands>& order) {
    BandNumbers numbers{};
    for (std::size_t i = 0; i < numbers.size(); i += 2) {
        const std::uint8_t two = in.u8();
        numbers[order[i]] = two & 15;
        numbers[order[i + 1]] = two >> 4;
    }
    return numbers;
}

std::vector<Rect> readAreas(PduReader& in, int count, const Rect& limits) {
    std::vector<Rect> areas;
    for (int i = 0; i < count; ++i) {
        Rect area;
        for (int* const value : {&area.x, &area.y, &area.width, &area.height}) *value = in.u16();
        area.x += limits.x;
        area.y += limits.y;
        area = area.intersect(limits);
        if (!area.empty()) areas.push_back(area);
    }
    return areas;
}

void drawTile(const TilePixels& pixels, Point corner, const std::vector<Rect>& areas,
              Framebuffer& surface, std::vector<Rect>& damage) {
    for (const Rect& area : areas) {
        const Rect changed = copyPixels(pixels.data(), {corner.x, corner.y, kTileSize, kTileSize},
                                        area, surface);
        if (!changed.empty()) damage.push_back(changed);
    }
}

}  // namespace solidvnc::rdp
