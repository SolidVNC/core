// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <random>

#include "video_rate.h"

using namespace solidvnc;

namespace {

constexpr Size kSize{1920, 1080};
constexpr int kFullRate = 1920 * 1080 * 3;

/** A network and a client that exist only as numbers. */
struct Network {
    double delay;       ///< The seconds to the client and back.
    double speed;       ///< The bits for one second.
    double work = 0.005;  ///< The seconds that the client uses for one frame.
};

/** Plays a video through a network. */
class Player {
public:
    /**
     * Play frames. Their sizes are different, as with a real encoder.
     * @param network  The network.
     * @param frames   The number of frames.
     * @return The bit rate after these frames.
     */
    int play(const Network& network, int frames) {
        std::uniform_real_distribution<double> part(0.7, 1.3);
        for (int i = 0; i < frames; ++i) {
            const double bits = rate_.bitRate(kSize) / 30.0 * part(random_);
            rate_.sent(static_cast<std::size_t>(bits / 8), now_);
            const double seconds = network.delay + bits / network.speed + network.work * part(random_);
            now_ += std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::duration<double>(seconds));
            rate_.answered(now_);
        }
        return rate_.bitRate(kSize);
    }

private:
    rfb::VideoRate rate_;
    rfb::VideoRate::Time now_{};
    std::mt19937 random_{1};
};

}  // namespace

TEST_CASE("A fast network gets the full bit rate") {
    CHECK(Player().play({0.001, 1e9}, 300) == kFullRate);
    // A client that is far away or slow is not a slow network.
    CHECK(Player().play({0.2, 1e8}, 300) == kFullRate);
    CHECK(Player().play({0.002, 1e9, 0.08}, 300) == kFullRate);
}

TEST_CASE("The bit rate follows the speed of the network") {
    Player player;
    const Network slow{0.03, 2e6};
    CHECK(player.play({0.03, 1e8}, 100) == kFullRate);
    const int rate = player.play(slow, 100);
    CHECK(rate > 1'000'000);
    CHECK(rate < 2'500'000);
    CHECK(player.play({0.03, 1e8}, 200) == kFullRate);
    // There is a smallest quality.
    CHECK(player.play({0.03, 1e4}, 200) == kFullRate / 20);
}

TEST_CASE("The bit rate agrees with the size of the video") {
    rfb::VideoRate rate;
    CHECK(rate.bitRate({64, 64}) == 300'000);
    CHECK(rate.bitRate({1280, 720}) == 1280 * 720 * 3);
    CHECK(rate.bitRate({7680, 4320}) == 25'000'000);
    // An answer without an update changes nothing.
    rate.answered({});
    CHECK(rate.bitRate({1280, 720}) == 1280 * 720 * 3);
}
