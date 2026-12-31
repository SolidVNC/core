// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for all of the data that a client can send.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <thread>
#include <vector>

#include "solidvnc/base/recording.h"
#include "solidvnc/rfb/server_session.h"

using namespace solidvnc;

namespace {

constexpr Size kSize{100, 60};

/**
 * Supplies the data. At the end, it asks for the picture two times, because
 * a real client asks again after each update.
 */
class ClientStream final : public ReplayStream {
public:
    using ReplayStream::ReplayStream;

    std::size_t readSome(std::span<std::uint8_t> out) override {
        std::size_t count = ReplayStream::readSome(out);
        if (count > 0) return count;
        // Give the server time to send the last update.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (requests_ == 2) return 0;
        ++requests_;
        constexpr std::uint8_t kRequest[] = {3, 0, 0, 0, 0, 0, 0, 100, 0, 60};
        count = std::min(out.size(), sizeof kRequest);
        std::copy_n(kRequest, count, out.begin());
        return count;
    }

private:
    int requests_ = 0;
};

/** Accepts all clients and examines the values. */
class Server final : public rfb::ServerListener {
public:
    /**
     * Keep the screen.
     * @param screen  The screen.
     */
    explicit Server(rfb::ServerScreen& screen) : screen_(screen) {}

    rfb::Decision onSignIn(const rfb::SignInAttempt& attempt) override {
        static_cast<void>(attempt.matches("password"));
        return rfb::Decision::accept();
    }
    void onPointer(Point position, std::uint8_t) override {
        const Size size = screen_.layout().size;
        // A server uses this position, thus it must be in the picture.
        if (position.x < 0 || position.y < 0 || position.x >= size.width ||
            position.y >= size.height) {
            __builtin_trap();
        }
    }
    bool onResizeRequest(const rfb::ScreenLayout& layout) override {
        // A small limit keeps the test fast.
        if (layout.size.width > 256 || layout.size.height > 256) return false;
        screen_.resize(layout.size, layout.monitors);
        return true;
    }

private:
    rfb::ServerScreen& screen_;
};

/** Make a picture with one color, some colors and many colors. */
Framebuffer makePicture() {
    Framebuffer picture;
    picture.resize(kSize);
    for (int y = 0; y < kSize.height; ++y) {
        for (int x = 0; x < kSize.width; ++x) {
            const int color = x < 30 ? 1 : x < 60 ? (x * y) % 5 : x * 7919 + y * 104729;
            picture.row(y)[x] = static_cast<Pixel>(color) & 0xFFFFFF;
        }
    }
    return picture;
}

}  // namespace

/**
 * Do one test.
 * @param data  The data of the client.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const tls::Credentials credentials = tls::Credentials::generate("fuzz");
    static const Framebuffer picture = makePicture();
    rfb::ServerOptions options;
    options.minimumKeyBits = 0;
    options.acceptVncPassword = true;
    options.acceptNoPassword = true;
    options.maxClipboard = 4096;

    rfb::ServerScreen screen(kSize, "fuzz");
    const Rect all[] = {{0, 0, kSize.width, kSize.height}};
    screen.update(picture, all);
    screen.setCursor({{2, 2}, {0, 0}, std::vector<Pixel>(4, 0xFF00FF00)});
    Server server(screen);
    rfb::ServerSession session(
        std::make_unique<ClientStream>(std::vector<std::uint8_t>(data, data + size)), screen,
        credentials, server, options);
    // Only an error in the server gives this result.
    if (session.run().reason == EndReason::InternalError) __builtin_trap();
    return 0;
}
