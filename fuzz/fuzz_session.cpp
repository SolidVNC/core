// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for all of the data that a server can send.
#include <cstdint>
#include <memory>
#include <vector>

#include "solidvnc/base/recording.h"
#include "solidvnc/rfb/client_session.h"

using namespace solidvnc;

namespace {

/** Reads all of the values that a viewer uses. */
class Viewer final : public SessionListener {
public:
    bool onIdentity(const ServerIdentity&) override { return true; }

    std::optional<Credentials> onCredentials(const CredentialRequest&) override {
        return Credentials{"user", "password"};
    }

    void onUpdate(const Framebuffer& picture, const std::vector<Rect>& damage) override {
        for (const Rect& area : damage) {
            // A viewer copies these pixels, thus the area must be correct.
            if (!area.fitsIn(picture.size()) || area.empty()) __builtin_trap();
            sum = sum + picture.row(area.y + area.height - 1)[area.x + area.width - 1];
        }
    }

    volatile Pixel sum = 0;
};

}  // namespace

/**
 * Do one test.
 * @param data  The data of the server.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    rfb::ClientOptions options;
    // A small limit keeps the test fast.
    options.maxPixels = 256 * 256;
    options.maxClipboard = 4096;
    Viewer viewer;
    rfb::ClientSession session(
        std::make_unique<ReplayStream>(std::vector<std::uint8_t>(data, data + size)), viewer,
        options);
    // Only an error in the client gives this result.
    if (session.run().reason == EndReason::InternalError) __builtin_trap();
    return 0;
}
