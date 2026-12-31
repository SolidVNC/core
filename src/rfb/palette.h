// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace solidvnc::rfb {

/** The colors of a small area, in the sequence that they occur. */
class Palette {
public:
    static constexpr int kMaxColors = 256;

    /** Remove all of the colors. */
    void clear() {
        for (int i = 0; i < count_; ++i) slots_[slotOf_[static_cast<std::size_t>(i)]] = 0;
        count_ = 0;
    }

    /**
     * Get the index of a color, and add the color if it is new.
     * @param color  The color.
     * @return The index, or -1 if the palette is full.
     */
    int add(std::uint32_t color) {
        std::size_t slot = (color * 2654435769U) >> 22;
        while (const int index = slots_[slot]) {
            if (colors_[static_cast<std::size_t>(index - 1)] == color) return index - 1;
            slot = (slot + 1) % slots_.size();
        }
        if (count_ == kMaxColors) return -1;
        colors_[static_cast<std::size_t>(count_)] = color;
        slotOf_[static_cast<std::size_t>(count_)] = static_cast<std::uint16_t>(slot);
        slots_[slot] = static_cast<std::uint16_t>(++count_);
        return count_ - 1;
    }

    /** Get the number of colors. */
    int size() const noexcept { return count_; }

    /** Get the colors. */
    std::span<const std::uint32_t> colors() const noexcept {
        return {colors_.data(), static_cast<std::size_t>(count_)};
    }

private:
    std::array<std::uint32_t, kMaxColors> colors_;
    std::array<std::uint16_t, kMaxColors> slotOf_;
    std::array<std::uint16_t, 1024> slots_{};  ///< A hash table with index + 1, or 0.
    int count_ = 0;
};

}  // namespace solidvnc::rfb
