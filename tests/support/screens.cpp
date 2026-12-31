// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "screens.h"

#include <algorithm>
#include <vector>

namespace solidvnc::test {
namespace {

/**
 * Make a color.
 * @param red    The red part, from 0 to 255.
 * @param green  The green part, from 0 to 255.
 * @param blue   The blue part, from 0 to 255.
 */
Pixel rgb(int red, int green, int blue) {
    return static_cast<Pixel>(red) << 16 | static_cast<Pixel>(green) << 8 |
           static_cast<Pixel>(blue);
}

/**
 * Draw one false letter of 8 x 16 pixels with smooth edges.
 * @param picture     The picture.
 * @param x           The left side.
 * @param y           The top side.
 * @param letter      The number of the letter. It selects the shape.
 * @param ink         The color of the letter.
 * @param background  The color behind the letter.
 */
void drawLetter(Framebuffer& picture, int x, int y, int letter, Pixel ink, Pixel background) {
    Random shape(static_cast<std::uint32_t>(letter) + 100);
    const Pixel edge = (ink >> 1 & 0x7F7F7F) + (background >> 1 & 0x7F7F7F);
    for (int row = 3; row < 13; ++row) {
        const auto bits = shape.next();
        for (int column = 1; column < 7; ++column) {
            const auto value = bits >> (column * 2) & 3;
            if (value >= 2) picture.row(y + row)[x + column] = value == 3 ? ink : edge;
        }
    }
}

}  // namespace

Framebuffer textScreen(Size size, int firstLine) {
    constexpr Pixel kBackground = 0x1E1E1E;
    constexpr Pixel kInks[] = {0xD4D4D4, 0x569CD6, 0xCE9178, 0x6A9955, 0xDCDCAA};
    Framebuffer picture;
    picture.resize(size);
    picture.fill({0, 0, size.width, size.height}, kBackground);
    const int sidebar = std::min(200, size.width / 5);
    picture.fill({0, 0, sidebar, size.height}, 0x252526);
    for (int line = 0; (line + 1) * 18 <= size.height; ++line) {
        Random text(static_cast<std::uint32_t>(line + firstLine) + 1);
        int x = sidebar + 8 + text.below(6) * 32;
        for (int words = text.below(12); words > 0; --words) {
            const Pixel ink = kInks[text.below(5)];
            for (int letters = 2 + text.below(9); letters > 0 && x + 8 <= size.width; --letters) {
                drawLetter(picture, x, line * 18, text.below(26), ink, kBackground);
                x += 8;
            }
            x += 8;
        }
    }
    return picture;
}

Framebuffer photoScreen(Size size, std::uint32_t seed) {
    Framebuffer picture = gradientScreen(size);
    Random noise(seed);
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            Pixel& pixel = picture.row(y)[x];
            const std::uint32_t bits = noise.next();
            pixel = pixel ^ (bits & 0x070707);
        }
    }
    return picture;
}

Framebuffer gradientScreen(Size size) {
    Framebuffer picture;
    picture.resize(size);
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            picture.row(y)[x] = rgb(x * 255 / size.width, y * 255 / size.height,
                                    (x + y) * 255 / (size.width + size.height));
        }
    }
    return picture;
}

Framebuffer blockScreen(Size size, int colors, std::uint32_t seed) {
    Random random(seed);
    std::vector<Pixel> palette;
    for (int i = 0; i < colors; ++i) palette.push_back(random.next() & 0xFFFFFF);
    Framebuffer picture;
    picture.resize(size);
    for (int i = 0; i < 40 * colors; ++i) {
        const int x = random.below(size.width);
        const int y = random.below(size.height);
        const int width = 1 + random.below(std::min(24, size.width - x));
        const int height = 1 + random.below(std::min(24, size.height - y));
        picture.fill({x, y, width, height},
                     palette[static_cast<std::size_t>(random.below(colors))]);
    }
    return picture;
}

bool samePicture(const Framebuffer& a, const Framebuffer& b) {
    return a.size() == b.size() && std::equal(a.row(0), a.row(a.size().height), b.row(0));
}

std::uint64_t checksum(const Framebuffer& picture) {
    std::uint64_t value = 14695981039346656037ULL;
    const Pixel* end = picture.row(picture.size().height);
    for (const Pixel* p = picture.row(0); p != end; ++p) {
        for (int shift = 16; shift >= 0; shift -= 8) {
            value = (value ^ (*p >> shift & 255)) * 1099511628211ULL;
        }
    }
    return value;
}

}  // namespace solidvnc::test
