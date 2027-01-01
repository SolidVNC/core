// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Tests for the drawing commands. The expected pictures are text: one
// character for each pixel, with the color number as a hexadecimal digit.
#include <doctest/doctest.h>

#include <algorithm>

#include "ica_server.h"
#include "screens.h"
#include "solidvnc/base/error.h"
#include "thinwire.h"

using namespace solidvnc;
using namespace solidvnc::ica;
using namespace solidvnc::test;

namespace {

using Art = std::vector<std::string>;

/** A decoder with a small screen. */
class Screen final : public ThinwireListener, private InputStream {
public:
    /**
     * Start a screen. Its pixels are 0.
     * @param size    The size.
     * @param colors  16 or 256.
     */
    explicit Screen(Size size = {12, 6}, int colors = 256) : decoder_(*this, *this) {
        draw(DrawScript().screen(size, colors));
    }

    /**
     * Do all of the commands.
     * @param script  The commands.
     */
    void draw(const DrawScript& script) {
        data_ = script.data();
        position_ = 0;
        while (position_ < data_.size()) {
            decoder_.step();
            decoder_.render(picture_);
        }
    }

    /**
     * Get the picture as text. A dot is a pixel with the color 0.
     * @param dot  The character for the color 0.
     */
    Art art(char dot = '.') const {
        Art rows;
        for (int y = 0; y < picture_.size().height; ++y) {
            std::string row;
            for (int x = 0; x < picture_.size().width; ++x) {
                const auto color = std::find(kColors.begin(), kColors.end(), picture_.row(y)[x]);
                const auto index = static_cast<std::size_t>(color - kColors.begin());
                row += index == 0 ? dot : "0123456789abcdef?"[index];
            }
            rows.push_back(row);
        }
        return rows;
    }

    void onScreen(Size size) override {
        if (size.area() > 100000) throw LimitError("The screen is too large for a test.");
        picture_.resize(size);
    }
    void onPointer(const CursorImage& pointer) override { pointers.push_back(pointer); }

    /** Get the color of a pixel. */
    Pixel pixel(int x, int y) const { return picture_.row(y)[x]; }

    std::vector<CursorImage> pointers;

private:
    /** The colors of a screen with 16 colors. */
    static constexpr std::array<Pixel, 16> kColors{
        0x000000, 0x800000, 0x008000, 0x808000, 0x000080, 0x800080, 0x008080, 0x808080,
        0xC0C0C0, 0xFF0000, 0x00FF00, 0xFFFF00, 0x0000FF, 0xFF00FF, 0x00FFFF, 0xFFFFFF};

    /**
     * Give one byte each time, so that position_ is always correct.
     * @param out  Receives the byte.
     */
    std::size_t readSome(std::span<std::uint8_t> out) override {
        if (position_ == data_.size()) return 0;
        out[0] = data_[position_++];
        return 1;
    }

    Bytes data_;
    std::size_t position_ = 0;
    Framebuffer picture_;
    Thinwire decoder_;
};

}  // namespace

TEST_CASE("Thinwire fills areas") {
    Screen screen;
    DrawScript script;
    script.fill({1, 1, 4, 2}, 5);
    // Invert the pixels. This operation has no brush.
    script.bytes({3, 0x5A, 0x05}).area({4, 2, 3, 2});
    const Rect areas[] = {{8, 0, 2, 2}, {9, 3, 3, 9}};
    script.bytes({6, 0xF0, 3}).clip(areas);
    screen.draw(script);
    CHECK(screen.art() == Art{"........33..",  //
                              ".5555...33..",  //
                              ".555.55.....",  //
                              "....555..333",  //
                              ".........333",  //
                              ".........333"});
}

TEST_CASE("Thinwire fills an area with a pattern") {
    for (const int colors : {16, 256}) {
        CAPTURE(colors);
        Screen screen({10, 3}, colors);
        DrawScript script;
        // Object 0 is a pattern of two colors, which starts at the position 1, 0.
        script.bytes({3, 0xF0, 0x90, 0x80 | 0x10 | 0x20, 4});
        if (colors == 256) {
            script.bytes({2, 6});
        } else {
            script.bytes({2 | 6 << 4});
        }
        script.bytes({1, 0xF0, 0xCC, 0xAA, 0, 0, 0, 0, 0}).area({0, 0, 10, 3});
        screen.draw(script);
        const Art expected{"2666622226", "2662266226", "2626262626"};
        CHECK(screen.art() == expected);
        // Use the object again, and then the last brush.
        script = DrawScript();
        script.fill({0, 0, 10, 3}, 1).bytes({3, 0xF0, 0x10}).area({0, 0, 10, 2});
        script.bytes({3, 0xF0, 0x8E}).area({0, 2, 10, 1});
        screen.draw(script);
        CHECK(screen.art() == expected);
    }
}

TEST_CASE("Thinwire copies an area that overlaps") {
    Screen screen;
    DrawScript script;
    script.fill({0, 0, 2, 2}, 1).fill({2, 0, 2, 2}, 2).fill({0, 2, 4, 1}, 3);
    // The simple operation has a flag in the source position.
    script.bytes({4}).pair(0, 0x800).area({1, 1, 4, 3});
    screen.draw(script);
    CHECK(screen.art() == Art{"1122........",  //
                              "11122.......",  //
                              "31122.......",  //
                              ".3333.......",  //
                              "............",  //
                              "............"});
    // Copy with a clip area.
    const Rect areas[] = {{7, 0, 2, 1}, {7, 1, 3, 2}};
    script = DrawScript();
    script.bytes({4}).pair(0x800, 0x800).pair(6, 0).clip(areas);
    screen.draw(script);
    CHECK(screen.art() == Art{"1122...12...",  //
                              "11122..112..",  //
                              "31122..112..",  //
                              ".3333.......",  //
                              "............",  //
                              "............"});
}

TEST_CASE("Thinwire keeps and draws an area of the screen") {
    for (const int colors : {16, 256}) {
        CAPTURE(colors);
        Screen screen({12, 6}, colors);
        DrawScript script;
        script.fill({1, 1, 3, 2}, 4).fill({2, 2, 3, 2}, 5);
        // Keep the area 1, 1, 4, 3 with the handle 0x102, and then remove it.
        script.bytes({7, 1, 2, 0, 1, 1, 2, 3});
        if (colors == 256) script.number(0, 2);
        script.fill({0, 0, 12, 6}, 0);
        script.bytes({8, 1, 2}).bytes({8, 0x81, 2, 0, 8, 3});
        screen.draw(script);
        CHECK(screen.art() == Art{"............",  //
                                  ".444........",  //
                                  ".4555.......",  //
                                  "..555...444.",  //
                                  "........4555",  //
                                  ".........555"});
    }
}

TEST_CASE("Thinwire draws pictures with each depth") {
    Screen screen;
    DrawScript script;
    // One bit for each pixel, with the background 2 and the text color 3.
    script.bytes({2}).pair(0, 0x800).bytes({2, 3}).number(0, 2).bytes({2, 1});
    script.number(2, 2).bytes({0xA0, 0x40});
    // Four bits, with the standard colors.
    script.bytes({2}).pair(4, 0).number(0x10, 2).bytes({3, 1, });
    script.number(4, 2).bytes({0x12, 0x34, 0x56, 0x71});
    // Eight bits in the cache, and with the operation XOR. The picture starts with a header of 8 bytes.
    script.bytes({2}).pair(9, 0x400).bytes({0x66}).number(0x60, 2).bytes({1, 1});
    script.number(7, 2).number(4, 2).bytes({1, 2, 3, 4});
    script.bytes({2}).pair(0, 3).number(0x80 | 0x20 | 7 << 8, 2).bytes({1});
    screen.draw(script);
    CHECK(screen.art() == Art{"323.1234.12.",  //
                              "232.5671.34.",  //
                              "............",  //
                              "12..........",  //
                              "34..........",  //
                              "............"});

}

TEST_CASE("Thinwire draws small pictures with different colors") {
    Screen screen;
    Bytes colors(16, 0);
    std::copy_n(Bytes{6, 5, 4}.begin(), 3, colors.begin());
    DrawScript script;
    // The picture has its own colors. The server keeps it at the block 7.
    script.bytes({2}).pair(0, 0).number(0x51, 2).bytes({3, 0}).bytes(colors);
    script.number(7, 2).number(2, 2).bytes({0x01, 0x21});
    // The next pictures use the same colors: a new one and the one in the cache.
    script.bytes({2}).pair(0, 1).number(0x12, 2).bytes({3, 0}).number(2, 2).bytes({0x22, 0x10});
    script.bytes({2}).pair(0, 2).number(0x80 | 0x20 | 7 << 8, 2).bytes({0x80});
    // The standard colors do not replace them.
    script.bytes({2}).pair(0, 3).number(0x80 | 0x20 | 7 << 8, 2).bytes({0x00});
    script.bytes({2}).pair(0, 4).number(0x80 | 0x20 | 7 << 8, 2).bytes({0x80});
    screen.draw(script);
    CHECK(screen.art() == Art{"6545........",  //
                              "4456........",  //
                              "6545........",  //
                              ".121........",  //
                              "6545........",  //
                              "............"});
}

TEST_CASE("Thinwire draws the parts of a picture that a clip area shows") {
    Screen screen;
    // Each pixel that is not a part of the clip areas stays.
    Raster picture({4, 3});
    for (int i = 0; i < 12; ++i) picture.row(i / 4)[i % 4] = static_cast<std::uint8_t>(i % 7);
    DrawScript script;
    const Bytes command = DrawScript().picture(picture, {6, 2}).data();
    const std::span<const std::uint8_t> body = std::span(command).subspan(1);
    const Rect areas[] = {{7, 2, 1, 1}, {7, 3, 2, 2}};
    script.bytes({10}).pair(0, 0).bytes(body).clip(areas);
    // Two columns from the end of the picture.
    script.bytes({9}).pair(0x800 | 1, 2).bytes(body);
    screen.draw(script);
    CHECK(screen.art() == Art{"............",  //
                              "............",  //
                              "......23....",  //
                              "......6.6...",  //
                              "......343...",  //
                              "............"});
}

TEST_CASE("Thinwire draws text") {
    Screen screen({20, 10});
    DrawScript script;
    script.text("ab", {2, 1}, 3, 1);
    screen.draw(script);
    Art expected(10, std::string(20, '.'));
    for (std::size_t y = 0; y < 8; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            const int row = testLetter("ab"[x / 8])[y];
            expected[y + 1][x + 2] = row >> (7 - x % 8) & 1 ? '3' : '1';
        }
    }
    CHECK(screen.art() == expected);
    // The letters come from the cache now.
    const std::size_t newLength = script.data().size();
    DrawScript second = script;
    second.text("ab", {2, 1}, 3, 1);
    CHECK(second.data().size() - newLength < newLength - 20);
    Screen other({20, 10});
    other.draw(second);
    CHECK(other.art() == expected);
}

TEST_CASE("Thinwire draws lines") {
    Screen screen;
    DrawScript script;
    // A horizontal line, a vertical line from its end, and a diagonal line. The end is not drawn.
    script.lines(0, 6);
    script.bytes({0x20});
    script.point({1, 0});
    script.number(6 * 16, 2);
    script.bytes({0x42}).number(4 * 16, 2);
    script.bytes({0x61});
    script.point({0, 5});
    script.point({4, 1});
    screen.draw(script);
    CHECK(screen.art() == Art{".666666.....",  //
                              "......6.....",  //
                              "...6..6.....",  //
                              "..6...6.....",  //
                              ".6..........",  //
                              "6..........."});
}

TEST_CASE("Thinwire draws lines with gaps and clips") {
    Screen screen({20, 4});
    DrawScript script;
    constexpr int kStyle = 2;
    // Dashes of 3 pixels and gaps of 3 pixels from the mask AA.
    script.lines(3 << kStyle, 6, {0}).bytes({0x61});
    script.point({0, 0});
    script.point({16, 0});
    // One pixel, and one gap.
    script.lines(1 << kStyle, 6, {0}).bytes({0x61});
    script.point({0, 1});
    script.point({8, 1});
    // Two units and one unit from a list, in a clip rectangle of 7 x 1 at 2, 2.
    script.lines(7 << kStyle | 1, 6, {0, 2, 2, 0, 1, 0});
    script.number(2 << 3 | 2 << 14, 3).bytes({6}).bytes({0x61});
    script.point({0, 2});
    script.point({19, 2});
    // The server selects the visible parts: the pixels 1 to 2 and 5 to 6.
    script.lines(2, 6).bytes({0x61});
    script.point({3, 3});
    script.point({13, 3});
    script.number(1 << 1 | 2 << 17, 4).number(1 | 5 << 1 | 6 << 17, 4);
    screen.draw(script);
    CHECK(screen.art() == Art{"666...666...666.....",  //
                              "6.6.6.6.............",  //
                              "..6666..............",  //
                              "....66..66.........."});
}

TEST_CASE("Thinwire closes a figure and draws an ellipse") {
    Screen screen({12, 7});
    DrawScript script;
    script.lines(0, 6).bytes({0x01 | 0x08 | 0x10});
    script.point({1, 1});
    script.point({5, 1});
    script.point({5, 5});
    script.point({1, 5}, true);
    screen.draw(script);
    CHECK(screen.art() == Art{"............",  //
                              ".66666......",  //
                              ".6...6......",  //
                              ".6...6......",  //
                              ".6...6......",  //
                              ".66666......",  //
                              "............"});

    // A large circle. The distance to its center must be correct at each point.
    Screen large({101, 101});
    script = DrawScript();
    script.lines(0, 6).bytes({0x80 | 0x04 | 0x01});
    script.point({0, 0});
    script.point({100, 100});
    script.point({78, 22}, true);
    large.draw(script);
    int count = 0;
    const Art art = large.art();
    for (int y = 0; y < 101; ++y) {
        for (int x = 0; x < 101; ++x) {
            if (art[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] == '.') continue;
            ++count;
            const int square = (x - 50) * (x - 50) + (y - 50) * (y - 50);
            CHECK(square > 48 * 48);
            CHECK(square < 52 * 52);
        }
    }
    CHECK(count > 270);
}

TEST_CASE("Thinwire draws short lines") {
    Screen screen;
    DrawScript script;
    script.lines(0, 6).bytes({0xE0});
    script.bytes({0x81}).number(1 << 1 | 2 << 3 | 1 << 14, 3).number(8 << 3, 2);   // To the right.
    script.bytes({0x81}).number(1 | 2 << 1 | 5 << 3, 2);                           // Down.
    screen.draw(script);
    CHECK(screen.art() == Art{"............",  //
                              "..6666666...",  //
                              "........6...",  //
                              "........6...",  //
                              "........6...",  //
                              "............"});
}

TEST_CASE("Thinwire changes the colors") {
    Screen screen;
    DrawScript script;
    script.fill({0, 0, 1, 1}, 5);
    script.bytes({0x87}).number(5, 2).bytes({0, 0x12, 0x34, 0x56});
    screen.draw(script);
    CHECK(screen.pixel(0, 0) == 0x123456);
    // Keep the colors, change them, and use them from the cache.
    script = DrawScript();
    script.bytes({0x87}).number(1 << 14 | 5, 2).number(3 << 4, 2).bytes({0, 1, 2, 3});
    script.bytes({0x87}).number(5, 2).bytes({0, 9, 9, 9});
    screen.draw(script);
    CHECK(screen.pixel(0, 0) == 0x090909);
    screen.draw(DrawScript().bytes({0x87}).number(2 << 14 | 5, 2).number(3 << 4, 2));
    CHECK(screen.pixel(0, 0) == 0x010203);
}

TEST_CASE("Thinwire makes the mouse pointer") {
    Screen screen;
    DrawScript script;
    Bytes masks(256);
    std::fill_n(masks.begin(), 128, std::uint8_t{0xFF});
    masks[0] = 0x3F;    // The first two pixels are not transparent.
    masks[128] = 0x50;  // White, and one pixel that inverts the screen.
    // Keep the pointer with its hot spot in the slot 1.
    script.bytes({5, 0x20 | 0x08 | 1, 4, 7}).bytes(masks);
    script.bytes({5, 0x80}).bytes({5, 0x10 | 1});
    screen.draw(script);
    REQUIRE(screen.pointers.size() == 3);
    const CursorImage& pointer = screen.pointers[0];
    CHECK(pointer.size == Size{32, 32});
    CHECK(pointer.hotspot == Point{4, 7});
    CHECK(pointer.pixels[0] == 0xFF000000);
    CHECK(pointer.pixels[1] == 0xFFFFFFFF);
    CHECK(pointer.pixels[2] == 0);
    CHECK(pointer.pixels[3] == 0xFF000000);
    CHECK(pointer.pixels[4] == 0);
    CHECK(screen.pointers[1].size.area() == 0);
    CHECK(screen.pointers[2].pixels == pointer.pixels);
    CHECK(screen.pointers[2].hotspot == pointer.hotspot);

    // A pointer with 16 colors.
    Bytes colors(512);
    colors[0] = 0x91;
    script = DrawScript();
    script.bytes({5, 0x40 | 0x20, 0, 0}).bytes(std::span(masks).first(128)).bytes({0});
    script.bytes(colors);
    screen.draw(script);
    CHECK(screen.pointers[3].pixels[0] == 0xFFFF0000);
    CHECK(screen.pointers[3].pixels[1] == 0xFF800000);
    CHECK(screen.pointers[3].pixels[2] == 0);
}

TEST_CASE("Thinwire does each command") {
    for (const int colors : {16, 256}) {
        CAPTURE(colors);
        Screen screen({100, 60}, colors);
        CHECK_NOTHROW(screen.draw(drawEachCommand({100, 60}, colors)));
        CHECK(screen.pointers.size() == 4);
    }
}

TEST_CASE("Thinwire refuses incorrect commands") {
    const std::initializer_list<int> commands[] = {
        {0x40},                                     // An unknown command.
        {3, 0xCC, 0, 0, 0, 0},                      // A source that is not there.
        {3, 0xF0, 0x8C},                            // An unknown brush.
        {2, 0, 0, 0, 0xA0, 9},                      // A picture that is not in the cache.
        {2, 0, 0, 0, 0x20, 0, 1, 1, 9, 0},          // A picture that is too long.
        {2, 0, 0, 0, 0x20, 0, 1, 1, 0, 0},          // A picture that is empty.
        {8, 0, 1},                                  // An area that is not in the cache.
        {5, 0x10},                                  // A pointer that is not in the cache.
        {0x80, 0, 13, 6, 0x85, 2, 0, 0, 6, 0, 0},   // An ellipse without all of its points.
        {3, 0xF0},                                  // The end of the data.
    };
    for (const auto& command : commands) {
        Screen screen;
        CHECK_THROWS_AS(screen.draw(DrawScript().bytes(command)), Error);
    }
}

TEST_CASE("Thinwire accepts all data without a failure") {
    Random random(11);
    const DrawScript good = drawEachCommand({100, 60}, 256);
    for (int i = 0; i < 1500; ++i) {
        Bytes data = good.data();
        const int changes = 1 + random.below(4);
        for (int k = 0; k < changes; ++k) {
            data[static_cast<std::size_t>(random.below(static_cast<int>(data.size())))] =
                static_cast<std::uint8_t>(random.next());
        }
        Screen screen;
        try {
            screen.draw(DrawScript().bytes(data));
        } catch (const Error&) {
        }
    }
}
