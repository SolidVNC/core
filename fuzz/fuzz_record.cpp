// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for the files of the session recordings.
#include <cstdint>
#include <memory>

#include "memory_file.h"
#include "solidvnc/record/player.h"

using namespace solidvnc;

namespace {

/** Goes to the end of the recording, then to the start, and then stops. */
class Viewer final : public SessionListener {
public:
    void onUpdate(const Framebuffer&, const std::vector<Rect>&) override {
        if (++updates_ == 1) return player->seek(0);
        player->stop();
    }

    record::Player* player = nullptr;

private:
    int updates_ = 0;
};

}  // namespace

/**
 * Do one test.
 * @param data  The file.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    Viewer viewer;
    record::Player player(std::make_unique<test::MemorySource>(test::Bytes(data, data + size)),
                          viewer, {.maxPixels = 1024 * 1024});
    viewer.player = &player;
    player.pause(true);
    player.seek(0xFFFFFFFF);
    player.run();
    return 0;
}
