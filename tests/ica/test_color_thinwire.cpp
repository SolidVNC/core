// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Tests for the drawing commands of the full-color format. The expected
// pictures are text: one character for each pixel.
#include <doctest/doctest.h>

#include <string>
#include <utility>

#include "color_script.h"
#include "ica_server.h"
#include "solidvnc/base/error.h"
#include "thinwire_screen.h"

using namespace solidvnc;
using namespace solidvnc::ica;
using namespace solidvnc::test;

namespace {

using Art = std::vector<std::string>;

constexpr Pixel kRed = 0xFF0000;
constexpr Pixel kGreen = 0x00FF00;
constexpr Pixel kBlue = 0x0000FF;
constexpr Pixel kWhite = 0xFFFFFF;

/** A decoder with a small screen that has full colors. */
class ColorScreen final : public ThinwireScreen {
public:
    /**
     * Start a black screen.
     * @param script  Receives the commands.
     * @param size    The size.
     * @param bits    The bits for each pixel: 15 or 24.
     */
    explicit ColorScreen(ColorScript& script, Size size = {12, 6}, int bits = 24) {
        script.screen(size, bits);
    }

    /** Get the picture as text. A dot is a black pixel. */
    Art art() const {
        Art rows;
        for (int y = 0; y < picture().size().height; ++y) {
            std::string row;
            for (int x = 0; x < picture().size().width; ++x) {
                switch (pixel(x, y)) {
                    case 0: row += '.'; break;
                    case kRed: row += 'r'; break;
                    case kGreen: row += 'g'; break;
                    case kBlue: row += 'b'; break;
                    case kWhite: row += 'w'; break;
                    default: row += '?'; break;
                }
            }
            rows.push_back(row);
        }
        return rows;
    }
};

/**
 * Do commands on a new screen and get the picture.
 * @param write  Adds the commands to a ColorScript.
 * @param size   The size of the screen.
 */
template <class Write>
Art drawn(Write write, Size size = {12, 6}) {
    ColorScript script;
    ColorScreen screen(script, size);
    write(script);
    screen.draw(script);
    return screen.art();
}

/** Make a picture of 2 x 2 pixels: red and green, then blue and white. */
Bytes fourColors() {
    ColorRaster picture({2, 2});
    std::copy_n(std::array{kRed, kGreen, kBlue, kWhite}.begin(), 4, picture.row(0));
    return encodePicture(picture, 24, ColorCodec::Runs);
}

}  // namespace

TEST_CASE("The full-color format starts with an answer") {
    for (const int bits : {15, 24}) {
        CAPTURE(bits);
        ColorScript script;
        ColorScreen screen(script, {10, 5}, bits);
        script.fill({1, 1, 2, 2}, 0xFF8040);
        screen.draw(script);
        CHECK(screen.picture().size() == Size{10, 5});
        CHECK(screen.pixel(0, 0) == 0);
        // A color with 15 bits has the nearest 8 bits for each part.
        CHECK(screen.pixel(2, 2) == (bits == 24 ? 0xFF8040 : 0xFF8442));
        CHECK(screen.answers == std::vector<Bytes>{{0x15, 0x78, 0x56, 0x34, 0x12}});
    }
}

TEST_CASE("The full-color format fills areas") {
    const Art art = drawn([](ColorScript& script) {
        script.fill({1, 1, 4, 2}, kRed).bytes({0x9C}).area({2, 4, 3, 1});
        // Invert the pixels. This operation has no brush.
        script.bytes({0xA3, 0x55}).area({4, 2, 2, 1});
        // Two rectangles limit the first command. The second one ignores them.
        ColorScript limits;
        limits.bytes({5}).size({2, 2}).variable(0).distance({1, 3}).size({9, 9});
        const std::uint16_t name = script.object(limits.data());
        script.bytes({0x95}).at({7, 0}).number(name, 2).fill({0, 0, 12, 6}, kBlue);
        script.bytes({0x9E}).area({0, 0, 1, 1});
        // One rectangle, and no limit.
        script.bytes({0x94}).area({0, 5, 2, 1}).fill({0, 0, 12, 6}, kGreen);
        script.bytes({0x93, 0x9F}).color(kWhite).area({3, 5, 1, 1});
    });
    CHECK(art == Art{"b......bb...",  //
                     ".rrrr..bb...",  //
                     ".rrr?w......",  //
                     "........bbbb",  //
                     "..rrr...bbbb",  //
                     "gg.w....bbbb"});
}

TEST_CASE("The full-color format fills an area with a pattern") {
    const Art art = drawn([](ColorScript& script) {
        const std::uint16_t tile = script.object(fourColors());
        script.bytes({0x97, 0}).number(tile, 2).bytes({0xA3, 0xF0}).area({0, 0, 5, 2});
        // The position of the tile.
        script.bytes({0x97, 2}).number(tile, 2).position({1, 0});
        script.bytes({0xA3, 0xF0}).area({0, 2, 5, 2});
        script.bytes({0x96}).color(kRed).bytes({0xA3, 0xF0}).area({0, 4, 2, 1});
    });
    CHECK(art == Art{"rgrgr.......", "bwbwb.......", "grgrg.......", "wbwbw.......",
                     "rr..........", "............"});
}

TEST_CASE("The full-color format copies, keeps and hides areas") {
    const Art art = drawn([](ColorScript& script) {
        script.picture(fourColors(), {0, 0});
        script.bytes({0xA2, 0xCC}).area({0, 0, 2, 2}).at({1, 1});
        script.bytes({0xB1, 9}).area({0, 0, 3, 3}).fill({0, 0, 3, 3}, kWhite).bytes({0xB2, 9});
        // Each surface has its own position and its own colors.
        script.surface(300, Size{3, 2}).fill({0, 0, 3, 2}, kBlue).fill({1, 1, 1, 1}, kRed);
        script.surface(0).bytes({0x9C}).area({11, 5, 1, 1});
        script.bytes({0xA3, 0xCC, 4}).number(300, 2).at({6, 0});
        script.bytes({0xA3, 0xCC, 6}).number(300, 2).part({1, 1, 9, 9}).at({6, 3});
        // The screen can be its own source.
        script.bytes({0xA3, 0xCC, 6}).number(0, 2).part({6, 0, 3, 2}).at({8, 1});
        // A part that is not on the surface draws nothing.
        script.bytes({0xA3, 0xCC, 6}).number(300, 2).part({5, 5, 2, 2}).at({0, 0});
        script.bytes({0xB5}).variable(300);
    });
    CHECK(art == Art{"rg....bbb...",  //
                     "brg...brbbb.",  //
                     ".bw.....brb.",  //
                     "......rb....",  //
                     "............",  //
                     "...........w"});
}

TEST_CASE("The full-color format draws pictures with color numbers") {
    const Art art = drawn([](ColorScript& script) {
        Raster numbers({3, 2});
        for (int i = 0; i < 6; ++i) numbers.row(0)[i] = static_cast<std::uint8_t>(i % 4);
        const std::uint16_t name = script.object(encodePicture(numbers, 4));
        // Without a palette, the color 0 is black and the other ones are white.
        script.bytes({0xA1}).number(name, 2).at({0, 0});
        const std::uint16_t colors = script.object({3, 2, 255, 0, 0, 0, 255, 0, 0, 0, 255});
        script.bytes({0xA3, 0xCC, 1}).number(colors, 2).number(name, 2).at({4, 0});
        // The palette of the screen has the same colors from the number 1.
        script.bytes({0x9B, 1}).number(colors, 2).bytes({0xA1}).number(name, 2).at({8, 0});
        const std::uint16_t map = script.object({4, 1, 3, 2});
        script.bytes({0xA3, 0xCC, 3}).number(map, 2).number(name, 2).part({0, 0, 2, 2}).at({0, 3});
        script.bytes({0xA0}).part({1, 0, 2, 2}).number(name, 2).at({4, 3});
    });
    CHECK(art == Art{".ww.rgb..rg.",  //
                     "w.w.wrg.b.r.",  //
                     "............",  //
                     "bg..rg......",  //
                     "bb...r......",  //
                     "............"});
}

TEST_CASE("The full-color format draws text") {
    const Art art = drawn(
        [](ColorScript& script) {
            // A letter of 2 x 2 pixels with an offset, and a gap before it.
            const std::uint16_t letter = script.object(
                ColorScript().bytes({2}).size({1, 1}).distance({0, 1}).distance({1, 0}).bytes({0x80, 0xC0}).data());
            script.bytes({0x99}).color(kRed).bytes({0xA4}).area({0, 0, 9, 4}).bytes({2}).at({1, 0});
            script.number(letter, 2).number(letter, 2).number(letter, 2);
            // The background, and a clip area.
            script.bytes({0x98, 0x9A}).color(kBlue).bytes({0x94}).area({10, 0, 2, 6});
            script.bytes({0xA4}).area({9, 1, 3, 3}).bytes({0}).at({9, 0}).number(letter, 2);
        },
        {12, 4});
    CHECK(art == Art{"............",  //
                     ".r..r..r..bb",  //
                     ".rr.rr.rr.rb",  //
                     "..........bb"});
}

TEST_CASE("The full-color format draws lines") {
    const Art art = drawn(
        [](ColorScript& script) {
            // To the right, then around a corner: two pixels up that are not visible, then one pixel.
            const std::uint16_t steps = script.object({0, 1, 0, 0, 0x80 | 4, 3, 1, 2, 0x81});
            script.bytes({0xA5, 0x10}).color(kRed).at({1, 5}).number(steps, 2);
            const std::uint16_t points = script.object(
                ColorScript().bytes({1}).number(1, 2).distance({3, 3}).distance({2, 0}).data());
            script.bytes({0xA5, 0x11}).color(kGreen).at({6, 0}).number(points, 2);
            // An operation that ignores the color of the pen: white.
            script.bytes({0xA5, 0x09, 0}).at({6, 4}).number(points, 2);
        },
        {12, 6});
    CHECK(art == Art{"......g.....",  //
                     ".......g....",  //
                     "........g...",  //
                     ".....r...gg.",  //
                     "......w.....",  //
                     ".rrrr..w...."});
}

TEST_CASE("The full-color format changes the pointer") {
    ColorScript script;
    ColorScreen screen(script);
    Raster mask({8, 4});
    // The first two rows keep the screen, and the other ones invert it.
    mask.row(0)[0] = mask.row(0)[1] = mask.row(2)[1] = mask.row(3)[2] = 1;
    const std::uint16_t masks = script.object(encodePicture(mask, 1));
    script.bytes({0x91, 1}).position({1, 1}).number(masks, 2).bytes({0x92, 0xBC});
    ColorRaster colors({8, 4});
    std::fill_n(colors.row(0), 32, kRed);
    const std::uint16_t picture = script.object(encodePicture(colors, 24, ColorCodec::Runs));
    script.bytes({0x91, 0}).position({7, 3}).bytes({0}).number(picture, 2).number(masks, 2);
    screen.draw(script);

    REQUIRE(screen.pointers.size() == 4);
    const CursorImage& plain = screen.pointers[0];
    CHECK(plain.size == Size{8, 2});
    CHECK(plain.hotspot.x == 1);
    CHECK(plain.pixels[0] == 0);
    CHECK(plain.pixels[1] == 0xFF000000);
    CHECK(plain.pixels[10] == 0xFFFFFFFF);
    CHECK(screen.pointers[1].size == Size{});
    CHECK(screen.pointers[2].pixels == plain.pixels);
    CHECK(screen.pointers[3].size == Size{8, 4});
    CHECK(screen.pointers[3].pixels[1] == 0);
    CHECK(screen.pointers[3].pixels[2] == 0xFFFF0000);
}

TEST_CASE("The full-color format keeps the objects that the server uses again") {
    const Art art = drawn([](ColorScript& script) {
        const Bytes picture = fourColors();
        const std::span<const std::uint8_t> all(picture);
        // An object in two parts.
        const std::uint16_t divided = script.object(Bytes(all.begin(), all.begin() + 5));
        script.bytes({0xA8}).variable(static_cast<std::uint32_t>(all.size() - 5)).bytes(all.subspan(5));
        script.bytes({0xA1}).number(divided, 2).at({0, 0});
        // Keep the oldest object of three. It gets the number 3.
        script.object({9, 9, 9});
        script.object({8});
        script.bytes({0xAD}).variable(3).bytes({1}).bytes({0xA1}).number(3, 2).at({3, 0});
    });
    CHECK(art[0] == "rg.rg.......");
    CHECK(art[1] == "bw.bw.......");
}

TEST_CASE("The full-color format answers the stopwatch") {
    ColorScript script;
    ColorScreen screen(script);
    script.bytes({0xAE, 5, 1, 0xAF, 5, 1, 0xAF, 6, 1, 0xB0}).bytes(Bytes(20)).bytes({0xBE, 1});
    screen.draw(script);
    REQUIRE(screen.answers.size() == 2);
    REQUIRE(screen.answers[1].size() == 7);
    CHECK(Bytes(screen.answers[1].begin(), screen.answers[1].begin() + 3) == Bytes{0x14, 5, 1});
}

TEST_CASE("The screen can change to the other format") {
    ColorScript color;
    ColorScreen screen(color);
    color.fill({0, 0, 12, 6}, kRed);
    screen.draw(color);
    screen.draw(DrawScript().screen({20, 10}, 256).fill({0, 0, 20, 10}, 1));
    CHECK(screen.picture().size() == Size{20, 10});
    CHECK(screen.pixel(19, 9) == 0x800000);
}

TEST_CASE("The full-color format refuses incorrect commands") {
    const Bytes picture = fourColors();
    const std::pair<const char*, ColorScript> kScripts[] = {
        {"unknown command", ColorScript().bytes({0xBF})},
        {"unknown surface", ColorScript().bytes({0xB6, 5})},
        {"new screen surface", ColorScript().bytes({0xB4, 0}).size({4, 4})},
        {"removed screen", ColorScript().bytes({0xB5, 0})},
        {"unknown area", ColorScript().bytes({0xB2, 1})},
        {"empty object", ColorScript().bytes({0xA1, 7, 0, 0})},
        {"picture as a clip area", ColorScript().bytes({0x95, 0, 0, 0})},
        {"picture as a letter", ColorScript().bytes({0xA4}).area({0, 0, 1, 1}).bytes({0, 0, 0, 0})},
        {"picture as a palette", ColorScript().bytes({0x9B, 0, 0, 0})},
        {"unknown line", ColorScript().bytes({0xA5, 3, 0, 0, 0})},
        {"large object", ColorScript().bytes({0xA6}).variable((1 << 18) + 1)},
        {"many removed objects", ColorScript().bytes({0xAD}).variable(257)},
        {"far position", ColorScript().bytes({0x9C}).distance({1 << 25, 0}).size({1, 1})},
        {"long number", ColorScript().bytes({0xB6, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF})},
    };
    for (const auto& [name, commands] : kScripts) {
        CAPTURE(name);
        ColorScript script;
        ColorScreen screen(script);
        script.object(picture);
        script.bytes(commands.data());
        CHECK_THROWS_AS(screen.draw(script), ProtocolError);
    }
    // The memory for hidden pictures has a limit.
    ColorScript script;
    ColorScreen screen(script);
    script.surface(1, Size{9000, 9000});
    CHECK_THROWS_AS(screen.draw(script), LimitError);
}

TEST_CASE("Each command of the full-color format has the correct length") {
    for (const int bits : {15, 24}) {
        CAPTURE(bits);
        ColorScript script = drawEachColorCommand({100, 60}, bits);
        // A command with an incorrect length changes the function of the next bytes.
        script.fill({99, 59, 1, 1}, kGreen);
        ThinwireScreen screen;
        screen.draw(script);
        CHECK(screen.pixel(99, 59) == kGreen);
    }
}
