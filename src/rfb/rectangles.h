// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The rectangles with pixels, which a server session and a recorder write.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "messages.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/geometry.h"

namespace solidvnc::rfb {

/**
 * Add the header of a rectangle to a message.
 * @param out       The message.
 * @param area      The rectangle.
 * @param encoding  The encoding number.
 */
inline void putHeader(ByteWriter& out, const Rect& area, std::int32_t encoding) {
    out.u16(clampToU16(area.x)).u16(clampToU16(area.y));
    out.u16(clampToU16(area.width)).u16(clampToU16(area.height)).s32(encoding);
}

/**
 * Cut the damaged areas into rectangles that an encoder permits.
 * @param areas  The areas.
 * @param limit  The largest rectangle.
 */
inline std::vector<Rect> cut(const std::vector<Rect>& areas, Size limit) {
    std::vector<Rect> list;
    for (const Rect& area : areas) {
        for (int y = 0; y < area.height; y += limit.height) {
            for (int x = 0; x < area.width; x += limit.width) {
                list.push_back({area.x + x, area.y + y, std::min(limit.width, area.width - x),
                                std::min(limit.height, area.height - y)});
            }
        }
    }
    return list;
}

/**
 * Remove an area from a list of areas.
 * @param areas  The list. An area can become some smaller ones.
 * @param hole   The area to remove.
 * @return True if the list had a part of the area.
 */
inline bool remove(std::vector<Rect>& areas, const Rect& hole) {
    std::vector<Rect> kept;
    bool found = false;
    for (const Rect& area : areas) {
        const Rect inside = area.intersect(hole);
        if (inside.empty()) {
            kept.push_back(area);
            continue;
        }
        found = true;
        const int right = inside.x + inside.width;
        const int bottom = inside.y + inside.height;
        for (const Rect& part : {Rect{area.x, area.y, area.width, inside.y - area.y},
                                 Rect{area.x, bottom, area.width, area.y + area.height - bottom},
                                 Rect{area.x, inside.y, inside.x - area.x, inside.height},
                                 Rect{right, inside.y, area.x + area.width - right, inside.height}}) {
            if (!part.empty()) kept.push_back(part);
        }
    }
    areas = std::move(kept);
    return found;
}

}  // namespace solidvnc::rfb
