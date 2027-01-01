// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The synthetic loads and the clock that the benchmarks share.
#pragma once

#include <algorithm>
#include <chrono>
#include <utility>
#include <vector>

#include "screens.h"

namespace solidvnc::test {

inline constexpr Size kScreen{1920, 1080};

/** One update: a picture and the area that changed. */
struct Update {
    Framebuffer picture;
    Rect area;
};

/** A synthetic load. */
struct Load {
    const char* name;
    std::vector<Update> updates;
};

/** Make the loads. */
inline std::vector<Load> makeLoads() {
    const Rect full{0, 0, kScreen.width, kScreen.height};
    std::vector<Load> loads;
    loads.push_back({"open window", {{textScreen(kScreen), full}}});

    Load typing{"typing", {}};
    const Framebuffer page = textScreen(kScreen);
    // Each key press changes an area of about one word.
    for (int i = 0; i < 100; ++i) {
        typing.updates.push_back({page, {400 + i % 50 * 8, 180 + i / 50 * 18, 60, 18}});
    }
    loads.push_back(std::move(typing));

    Load scroll{"scrolling", {}};
    for (int i = 0; i < 5; ++i) scroll.updates.push_back({textScreen(kScreen, 3 * i), full});
    loads.push_back(std::move(scroll));

    // A person goes from one window to the next, and back.
    Load windows{"window switch", {}};
    for (int i = 0; i < 9; ++i) {
        windows.updates.push_back({textScreen(kScreen, 1000 * (i % 3)), full});
    }
    loads.push_back(std::move(windows));

    loads.push_back({"photo", {{photoScreen(kScreen), full}}});
    return loads;
}

/**
 * Divide an area into parts, as a server does.
 * @param area    The area.
 * @param part    The largest part.
 * @param action  The function. Its parameter is the part.
 */
template <class Action>
void split(const Rect& area, Size part, Action action) {
    for (int y = 0; y < area.height; y += part.height) {
        for (int x = 0; x < area.width; x += part.width) {
            action(Rect{area.x + x, area.y + y, std::min(part.width, area.width - x),
                        std::min(part.height, area.height - y)});
        }
    }
}

/**
 * Measure an action. The fastest round has the least noise from the system.
 * @param rounds  The number of rounds.
 * @param action  The action.
 * @return The time of the fastest round in milliseconds.
 */
template <class Action>
double fastest(int rounds, Action action) {
    double best = 1e9;
    for (int round = 0; round < rounds; ++round) {
        const auto start = std::chrono::steady_clock::now();
        action();
        const std::chrono::duration<double, std::milli> time =
            std::chrono::steady_clock::now() - start;
        best = std::min(best, time.count());
    }
    return best;
}

}  // namespace solidvnc::test
