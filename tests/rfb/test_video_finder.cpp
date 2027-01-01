// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "video_finder.h"

using namespace solidvnc;
using rfb::VideoFinder;
using std::chrono::milliseconds;

namespace {

/** A screen with synthetic changes and a synthetic clock. */
class Screen {
public:
    Screen() { finder.resize({1920, 1080}); }

    /**
     * Change areas again and again.
     * @param areas     The areas.
     * @param duration  The time in milliseconds.
     * @param step      The time between two changes.
     * @param photo     True if the areas have many colors.
     */
    void play(const std::vector<Rect>& areas, int duration, int step = 33, bool photo = true) {
        for (int time = 0; time < duration; time += step) {
            now += milliseconds(step);
            std::vector<Rect> cells;
            for (const Rect& area : areas) {
                for (int y = area.y / 64 * 64; y < area.y + area.height; y += 64) {
                    for (int x = area.x / 64 * 64; x < area.x + area.width; x += 64) {
                        cells.push_back(area.intersect({x, y, 64, 64}));
                    }
                }
            }
            finder.add(cells, now, [&](const Rect&) { return photo; });
        }
    }

    /** Get the area of the video now. */
    std::optional<Rect> area() const { return finder.area(now); }

    VideoFinder finder;
    VideoFinder::Clock::time_point now = VideoFinder::Clock::now();
};

constexpr Rect kVideo{301, 203, 641, 361};
constexpr Rect kEven{300, 202, 642, 362};

}  // namespace

TEST_CASE("A video has an area with even sides, until it stops") {
    Screen screen;
    screen.play({kVideo}, 400);
    CHECK(!screen.area());
    screen.play({kVideo}, 400);
    CHECK(screen.area() == kEven);
    screen.play({kVideo}, 3000);
    CHECK(screen.area() == kEven);
    screen.now += milliseconds(250);
    CHECK(screen.area() == kEven);
    screen.now += milliseconds(100);
    CHECK(!screen.area());
    screen.play({kVideo}, 1000, 100);  // 10 frames in one second.
    CHECK(screen.area() == kEven);
}

TEST_CASE("Small, slow and simple changes are not video") {
    Screen screen;
    screen.play({{100, 100, 32, 32}}, 2000);           // A wait symbol.
    CHECK(!screen.area());
    screen.play({{500, 100, 2, 20}}, 3000, 500);       // A cursor that blinks.
    CHECK(!screen.area());
    screen.play({{0, 64, 1920, 900}}, 2000, 33, false);  // A page that scrolls.
    CHECK(!screen.area());
    screen.now += milliseconds(500);
    screen.play({{0, 1000, 1920, 20}}, 2000);          // A line of moving text.
    CHECK(!screen.area());
    // Two small areas that are not together.
    screen.play({{0, 0, 100, 100}, {1000, 800, 100, 100}}, 2000);
    CHECK(!screen.area());
}

TEST_CASE("One change beside the video does not change the area") {
    Screen screen;
    screen.play({kVideo}, 1000);
    for (int i = 0; i < 20; ++i) {
        CAPTURE(i);
        screen.play({{301, 192, 641, 8}}, 33);  // Text in the cells of the video.
        for (int frame = 0; frame < 40 + i; ++frame) {
            screen.play({kVideo}, 33);
            REQUIRE(screen.area() == kEven);
        }
    }
}

TEST_CASE("The area stays the same while the video has parts without changes") {
    Screen screen;
    screen.play({kVideo, {1500, 900, 32, 32}}, 1000);
    CHECK(screen.area() == kEven);
    // Only the lower part changes.
    const Rect lower{301, 363, 641, 201};
    screen.play({lower}, 1000);
    CHECK(screen.area() == kEven);
    screen.play({kVideo}, 1000);
    CHECK(screen.area() == kEven);
    screen.play({lower}, 5000);
    CHECK(screen.area() == Rect{300, 362, 642, 202});
    // A larger window.
    const Rect large{200, 100, 1280, 720};
    screen.play({large}, 2000);
    CHECK(screen.area() == large);
    // A much smaller window in the same place.
    screen.play({kVideo}, 5000);
    CHECK(screen.area() == kEven);
    screen.finder.resize({801, 601});
    CHECK(!screen.area());
    screen.play({{0, 0, 801, 601}}, 1000);
    CHECK(screen.area() == Rect{0, 0, 800, 600});
}
