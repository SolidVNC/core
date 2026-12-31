// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "pointer.h"

#include <string_view>

namespace solidvnc::rdp {
namespace {

/** The arrow. "X" is black, "." is white and a space is transparent. */
constexpr std::string_view kArrow[] = {
    "X          ",
    "XX         ",
    "X.X        ",
    "X..X       ",
    "X...X      ",
    "X....X     ",
    "X.....X    ",
    "X......X   ",
    "X.......X  ",
    "X........X ",
    "X.....XXXXX",
    "X..X..X    ",
    "X.X X..X   ",
    "XX  X..X   ",
    "X    X..X  ",
    "     X..X  ",
    "      XX   ",
};

}  // namespace

const CursorImage& arrowPointer() {
    static const CursorImage arrow = [] {
        CursorImage image{{static_cast<int>(kArrow[0].size()), static_cast<int>(std::size(kArrow))},
                          {0, 0},
                          {}};
        for (const std::string_view row : kArrow) {
            for (const char c : row) {
                image.pixels.push_back(c == ' ' ? 0 : c == 'X' ? 0xFF000000 : 0xFFFFFFFF);
            }
        }
        return image;
    }();
    return arrow;
}

}  // namespace solidvnc::rdp
