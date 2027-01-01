// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the size of a recording and the time to go to a position.
#include <chrono>
#include <cstdio>
#include <future>
#include <thread>

#include "loads.h"
#include "memory_file.h"
#include "solidvnc/record/player.h"
#include "solidvnc/record/recorder.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/** Tells when a picture comes. */
struct Viewer final : SessionListener {
    void onUpdate(const Framebuffer&, const std::vector<Rect>&) override { shown.set_value(); }
    std::promise<void> shown;
};

}  // namespace

/** Record each load with 10 pictures in each second, and then jump to its end. */
int main() {
    std::printf("%-14s %9s %9s %9s\n", "load", "pictures", "KB each", "seek ms");
    for (const Load& load : makeLoads()) {
        Bytes file;
        rfb::ServerScreen screen(kScreen, "bench");
        record::Recorder recorder(screen, std::make_unique<MemoryFile>(file));
        constexpr int kPictures = 30;
        for (int i = 0; i < kPictures; ++i) {
            const Update& update = load.updates[static_cast<std::size_t>(i) % load.updates.size()];
            Framebuffer picture = update.picture;
            // The screen ignores equal pixels, thus the changed area gets a new color.
            if (load.updates.size() == 1 || update.area.width < kScreen.width) {
                for (int y = 0; y < update.area.height; ++y) {
                    Pixel* row = picture.row(update.area.y + y) + update.area.x;
                    for (int x = 0; x < update.area.width; ++x) row[x] ^= i % 2 == 0 ? 0 : 0x010101;
                }
            }
            screen.update(picture, {&update.area, 1});
            std::this_thread::sleep_for(std::chrono::milliseconds(110));
        }
        recorder.stop();

        Viewer viewer;
        record::Player player(std::make_unique<MemorySource>(file), viewer);
        player.pause(true);
        player.seek(0xFFFFFFFF);
        const auto start = std::chrono::steady_clock::now();
        std::thread thread([&] { player.run(); });
        viewer.shown.get_future().wait();
        const std::chrono::duration<double, std::milli> time =
            std::chrono::steady_clock::now() - start;
        player.stop();
        thread.join();
        std::printf("%-14s %9d %9.1f %9.1f\n", load.name, kPictures,
                    static_cast<double>(file.size()) / 1024 / kPictures, time.count());
    }
    return 0;
}
