// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "damage_map.h"

#include <algorithm>

namespace solidvnc::rfb {

void DamageMap::resize(Size size) {
    clear(size);
    add({0, 0, size.width, size.height});
}

void DamageMap::clear(Size size) {
    size_ = size;
    columns_ = (size.width + kCell - 1) / kCell;
    const int rows = (size.height + kCell - 1) / kCell;
    cells_.assign(static_cast<std::size_t>(columns_) * static_cast<std::size_t>(rows), Rect{});
    count_ = 0;
}

void DamageMap::add(const Rect& area) {
    const Rect inside = area.intersect({0, 0, size_.width, size_.height});
    if (inside.empty()) return;
    const int right = inside.x + inside.width;
    const int bottom = inside.y + inside.height;
    for (int row = inside.y / kCell; row * kCell < bottom; ++row) {
        for (int column = inside.x / kCell; column * kCell < right; ++column) {
            const Rect part =
                inside.intersect({column * kCell, row * kCell, kCell, kCell});
            Rect& cell = cells_[static_cast<std::size_t>(row) * columns_ + column];
            if (cell.empty()) {
                cell = part;
                ++count_;
                continue;
            }
            const int cellRight = std::max(cell.x + cell.width, part.x + part.width);
            const int cellBottom = std::max(cell.y + cell.height, part.y + part.height);
            cell.x = std::min(cell.x, part.x);
            cell.y = std::min(cell.y, part.y);
            cell.width = cellRight - cell.x;
            cell.height = cellBottom - cell.y;
        }
    }
}

std::vector<Rect> DamageMap::take(int limit) {
    std::vector<Rect> list;
    // The rectangles that end at the top of the current row of cells.
    std::vector<std::size_t> above;
    for (std::size_t start = 0; count_ > 0 && limit > 0 && start < cells_.size(); start += columns_) {
        std::vector<std::size_t> current;
        for (int column = 0; column < columns_ && limit > 0; ++column) {
            Rect& cell = cells_[start + column];
            if (cell.empty()) continue;
            --count_;
            --limit;
            // Join the cells of a row if they have the same height.
            Rect* const left = current.empty() ? nullptr : &list[current.back()];
            if (left != nullptr && left->x + left->width == cell.x && left->y == cell.y &&
                left->height == cell.height) {
                left->width += cell.width;
            } else {
                current.push_back(list.size());
                list.push_back(cell);
            }
            cell = {};
        }
        // Join the rows if their rectangles have the same width.
        for (std::size_t& index : current) {
            for (const std::size_t upper : above) {
                Rect& top = list[upper];
                Rect& low = list[index];
                if (top.x == low.x && top.width == low.width && top.y + top.height == low.y) {
                    top.height += low.height;
                    low = {};
                    index = upper;
                    break;
                }
            }
        }
        above = std::move(current);
    }
    std::erase_if(list, [](const Rect& area) { return area.empty(); });
    return list;
}

}  // namespace solidvnc::rfb
