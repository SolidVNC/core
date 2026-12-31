// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/framebuffer.h"

#include <algorithm>
#include <cstring>

namespace solidvnc {

void Framebuffer::resize(Size size) {
    if (size == size_) return;
    std::vector<Pixel> pixels(static_cast<std::size_t>(size.area()));
    const int columns = std::min(size.width, size_.width);
    const int rows = std::min(size.height, size_.height);
    for (int y = 0; y < rows; ++y) {
        std::copy_n(row(y), columns,
                    pixels.begin() + static_cast<std::ptrdiff_t>(y) * size.width);
    }
    pixels_ = std::move(pixels);
    size_ = size;
}

void Framebuffer::fill(const Rect& area, Pixel color) noexcept {
    for (int y = area.y; y < area.y + area.height; ++y) {
        std::fill_n(row(y) + area.x, area.width, color);
    }
}

void Framebuffer::copy(const Rect& target, Point source) noexcept {
    const std::size_t bytes = static_cast<std::size_t>(target.width) * sizeof(Pixel);
    // Copy from the bottom when the picture moves down. If not, the copy
    // changes source rows before it reads them.
    const bool down = target.y > source.y;
    for (int i = 0; i < target.height; ++i) {
        const int y = down ? target.height - 1 - i : i;
        std::memmove(row(target.y + y) + target.x, row(source.y + y) + source.x, bytes);
    }
}

}  // namespace solidvnc
