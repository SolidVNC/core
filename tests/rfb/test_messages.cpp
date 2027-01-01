// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <functional>
#include <stdexcept>

#include "fake_server.h"
#include "screens.h"
#include "solidvnc/rfb/encodings.h"

using namespace solidvnc;
using namespace solidvnc::test;
namespace enc = solidvnc::rfb::encoding;

namespace {

/** Does an action at each bell of the server. */
class BellAction final : public EventLog {
public:
    void onBell() override { action(); }
    std::function<void()> action;
};

/**
 * Operate a session that sends messages at a bell.
 * @param server  The server data. The function adds the bell.
 * @param action  The function that sends.
 * @return The data that the client wrote for the bell.
 */
std::vector<std::uint8_t> sentAtBell(ServerScript& server,
                                     const std::function<void(Session&)>& action) {
    server.u8(2);
    BellAction log;
    auto stream = std::make_unique<ReplayStream>(
        std::vector<std::uint8_t>(server.data().begin(), server.data().end()));
    const ReplayStream& replay = *stream;
    rfb::ClientSession session(std::move(stream), log);
    std::size_t before = 0;
    log.action = [&] {
        before = replay.written().size();
        action(session);
    };
    session.run();
    return {replay.written().begin() + static_cast<std::ptrdiff_t>(before),
            replay.written().end()};
}

}  // namespace

TEST_CASE("The client reads the bell, the color map and the clipboard") {
    ServerScript server;
    server.handshake({8, 8});
    server.u8(1).pad(1).u16(0).u16(2).pad(12);
    server.u8(2);
    server.u8(3).pad(3).u32(5).text("caf\xE9!");
    server.u8(3).pad(3).u32(20).pad(20);  // This text is larger than the limit.
    server.u8(2);
    EventLog log;
    rfb::ClientOptions options;
    options.maxClipboard = 10;
    CHECK(playScript(server.data(), log, options).result.reason == EndReason::ServerClosed);
    CHECK(log.bells == 2);
    CHECK(log.clipboard == std::vector<std::string>{"caf\xC3\xA9!"});
}

TEST_CASE("The client refuses unknown messages and encodings") {
    EventLog log;
    ServerScript server;
    server.handshake({8, 8});
    SUBCASE("Message") { server.u8(77); }
    SUBCASE("Encoding") { server.update(1).rectangle({0, 0, 1, 1}, 999).pad(100); }
    SUBCASE("Rectangle outside of the picture") {
        server.update(1).rectangle({1, 0, 8, 8}, enc::kRaw).pad(1000);
    }
    CHECK(playScript(server.data(), log).result.reason == EndReason::ProtocolError);
}

TEST_CASE("The client refuses a screen that is too large") {
    EventLog log;
    ServerScript server;
    SUBCASE("At the start") { server.handshake({65535, 65535}); }
    SUBCASE("Later") {
        server.handshake({8, 8}).update(1).rectangle({0, 0, 65535, 65535}, enc::kDesktopSize);
    }
    CHECK(playScript(server.data(), log).result.reason == EndReason::LimitExceeded);
}

TEST_CASE("An update can end with LastRect") {
    const Framebuffer picture = blockScreen({8, 8}, 4, 1);
    const auto raw = makeEncoder(enc::kRaw);
    ServerScript server;
    server.handshake({8, 8}).update(0xFFFF);
    server.pixels(*raw, picture, {0, 0, 8, 8}).rectangle({0, 0, 0, 0}, enc::kLastRect);
    server.u8(2);
    EventLog log;
    playScript(server.data(), log);
    CHECK(log.updates == 1);
    CHECK(log.bells == 1);
    CHECK(samePicture(log.last, picture));
}

TEST_CASE("The list of changed areas has a limit") {
    ServerScript server;
    server.handshake({8, 8}).update(0xFFFF);
    for (int i = 0; i < 10000; ++i) server.rectangle({0, 0, 1, 1}, enc::kCopyRect).u32(0);
    server.rectangle({0, 0, 0, 0}, enc::kLastRect);
    EventLog log;
    playScript(server.data(), log);
    CHECK(log.updates == 1);
    CHECK(log.damage.size() <= 4096);
    CHECK(log.damage.front() == Rect{0, 0, 8, 8});
}

TEST_CASE("The client uses a new desktop size and asks for the full picture") {
    ServerScript server;
    server.handshake({8, 8}).update(1).rectangle({0, 0, 20, 10}, enc::kDesktopSize);
    EventLog log;
    const Played played = playScript(server.data(), log);
    CHECK(log.sizes == std::vector<Size>{{8, 8}, {20, 10}});
    const std::vector<std::uint8_t> request{3, 0, 0, 0, 0, 0, 0, 20, 0, 10};
    CHECK(std::vector(played.written.end() - 10, played.written.end()) == request);
}

TEST_CASE("The client keeps the screens and can ask for a new size") {
    ServerScript server;
    server.handshake({8, 8}).update(1).rectangle({0, 0, 30, 10}, enc::kExtendedDesktopSize);
    server.u8(2).pad(3);
    server.u32(7).u16(0).u16(0).u16(20).u16(10).u32(3);
    server.u32(8).u16(20).u16(0).u16(10).u16(10).u32(0);

    SUBCASE("The listener gets the screens") {
        EventLog log;
        playScript(server.data(), log);
        REQUIRE(log.monitors.size() == 2);
        CHECK(log.monitors[1] == Monitor{8, {20, 0, 10, 10}, 0});
        CHECK(log.sizes.back() == Size{30, 10});
    }
    SUBCASE("A refused request does not change the size") {
        server.update(1).rectangle({1, 1, 99, 99}, enc::kExtendedDesktopSize).pad(4);
        EventLog log;
        playScript(server.data(), log);
        CHECK(log.sizes.back() == Size{30, 10});
        CHECK(log.monitors.size() == 2);
    }
    SUBCASE("The request keeps the identity of the first screen") {
        const auto sent = sentAtBell(server, [](Session& session) {
            CHECK(has(session.features(), Feature::DesktopResize));
            CHECK(session.requestDesktopSize({800, 600}));
        });
        ByteWriter expected;
        expected.u8(251).pad(1).u16(800).u16(600).u8(1).pad(1);
        expected.u32(7).u16(0).u16(0).u16(800).u16(600).u32(3);
        CHECK(sent == std::vector(expected.data().begin(), expected.data().end()));
    }
}

TEST_CASE("The client reads the shape of the mouse pointer") {
    ServerScript server;
    server.handshake({8, 8}).update(2);
    server.rectangle({1, 0, 2, 1}, enc::kCursor).u32(0x112233FF).u32(0x445566FF).u8(0x40);
    server.rectangle({0, 0, 0, 0}, enc::kCursor);
    EventLog log;
    playScript(server.data(), log);
    REQUIRE(log.cursors.size() == 2);
    CHECK(log.cursors[0].hotspot == Point{1, 0});
    CHECK(log.cursors[0].pixels == std::vector<Pixel>{0, 0xFF665544});
    CHECK(log.cursors[1].size == Size{0, 0});
}

TEST_CASE("The client sends keys, mouse data and text") {
    ServerScript server;
    server.handshake({8, 8});
    const auto sent = sentAtBell(server, [](Session& session) {
        CHECK_FALSE(session.requestDesktopSize({10, 10}));  // The server cannot do this.
        CHECK(session.sendKey(0xFF0D, true));
        CHECK(session.sendPointer({300, -5}, kLeftButton));
        CHECK(session.sendClipboard("\xC3\xA9\xE2\x82\xAC"));
    });
    ByteWriter expected;
    expected.u8(4).u8(1).pad(2).u32(0xFF0D);
    expected.u8(5).u8(1).u16(300).u16(0);
    expected.u8(6).pad(3).u32(2).text("\xE9?");
    CHECK(sent == std::vector(expected.data().begin(), expected.data().end()));
}

TEST_CASE("The options select the encodings") {
    ServerScript server;
    server.handshake({8, 8});
    EventLog log;
    rfb::ClientOptions options;
    options.encodings = {enc::kZrle, enc::kHextile};
    const Played played = playScript(server.data(), log, options);
    // Version (12), security (1), ClientInit (1) and SetPixelFormat (20) come first.
    ByteWriter expected;
    expected.u8(2).pad(1).u16(8).s32(enc::kZrle).s32(enc::kHextile).s32(enc::kRaw);
    const auto start = played.written.begin() + 34;
    CHECK(std::equal(expected.data().begin(), expected.data().end(), start));

    options.encodings = {enc::kZstd};
    options.compressionMemory = 5 << 20;  // The client has two windows of 2 MB.
    const Played zstd = playScript(server.data(), log, options);
    ByteWriter window;
    window.u8(2).pad(1).u16(8).s32(enc::kZstd).s32(enc::kRaw).pad(5 * 4);
    window.s32(enc::kFirstZstdWindow + 21);
    std::vector<std::uint8_t> sent(zstd.written.begin() + 34, zstd.written.end());
    REQUIRE(sent.size() >= window.size());
    std::fill(sent.begin() + 12, sent.begin() + 32, std::uint8_t{0});
    CHECK(std::equal(window.data().begin(), window.data().end(), sent.begin()));

    options.compressionMemory = 0;
    CHECK_THROWS_AS(playScript(server.data(), log, options), std::invalid_argument);
    options.encodings = {12345};
    CHECK_THROWS_AS(playScript(server.data(), log, options), std::invalid_argument);
    options.encodings = {enc::kZrle, enc::kZrle};
    CHECK_THROWS_AS(playScript(server.data(), log, options), std::invalid_argument);
}
