// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>
#include <functional>
#include <stdexcept>

#include "color_script.h"
#include "fake_server.h"
#include "ica_server.h"
#include "modules.h"
#include "screens.h"
#include "solidvnc/ica/client_session.h"
#include "solidvnc/ica/framing.h"

using namespace solidvnc;
using namespace solidvnc::ica;
using namespace solidvnc::test;

namespace {

/** The commands of the picture that the tests use. */
DrawScript makeDrawing() {
    DrawScript drawing;
    drawing.screen({320, 200}, 256).bytes({1});
    drawing.fill({0, 0, 320, 200}, 7).fill({10, 20, 100, 50}, 1);
    drawing.text("Hello, SolidVNC", {12, 24}, 0, 9);
    Raster picture({120, 90});
    for (int y = 0; y < 90; ++y) {
        for (int x = 0; x < 120; ++x) picture.row(y)[x] = static_cast<std::uint8_t>(x / 7 * y / 5);
    }
    return drawing.picture(picture, {150, 60});
}

/** Sends input at the first update. */
class Typist final : public EventLog {
public:
    void onUpdate(const Framebuffer& picture, const std::vector<Rect>& areas) override {
        EventLog::onUpdate(picture, areas);
        if (updates == 1) act();
    }

    std::function<void()> act;
};

/**
 * Operate a session with prepared server data.
 * @param server   The server data.
 * @param log      Receives the events.
 * @param options  The settings.
 */
Played play(const Bytes& server, EventLog& log, ClientOptions options = {}) {
    auto stream = std::make_unique<ReplayStream>(server);
    const ReplayStream& replay = *stream;
    ica::ClientSession session(std::move(stream), log, std::move(options));
    Played played;
    played.result = session.run();
    played.written = replay.written();
    return played;
}

}  // namespace

TEST_CASE("A session gives the same picture with each protection of the data") {
    EventLog plain;
    play(IcaServer({}).draw(makeDrawing()).send(Bytes{5, 2, 1, 1}).data(), plain);
    CHECK(plain.last.size() == Size{320, 200});
    CHECK(plain.sizes == std::vector<Size>{{320, 200}});
    CHECK(plain.last.row(0)[0] == 0xC0C0C0);
    CHECK(plain.last.row(69)[109] == 0x800000);
    REQUIRE(plain.security.size() == 1);
    CHECK_FALSE(plain.security[0].weakPassword);

    for (const bool compress : {false, true}) {
        for (const bool encrypt : {false, true}) {
            CAPTURE(compress);
            CAPTURE(encrypt);
            IcaServer server({encrypt, compress});
            server.draw(makeDrawing());
            if (encrypt) server.stopEncryption();
            server.draw(DrawScript().fill({0, 0, 1, 1}, 3)).send(Bytes{5, 2, 1, 1});
            EventLog log;
            ClientOptions options;
            options.basicKey = kTestKey;
            const Played played = play(server.data(), log, options);
            CHECK(played.result.reason == EndReason::ServerClosed);
            CHECK(log.last.row(0)[0] == 0x808000);
            log.last.row(0)[0] = plain.last.row(0)[0];
            CHECK(samePicture(log.last, plain.last));
            REQUIRE(log.security.size() == 1);
            CHECK(log.security[0].weakPassword == encrypt);
            CHECK(log.security[0].encryptionBits == 0);
        }
    }
}

TEST_CASE("A session accepts buffers with each priority") {
    EventLog plain;
    play(IcaServer({}).draw(makeDrawing()).data(), plain);
    for (const Priority priority : {Priority::Medium, Priority::Low, Priority::Background}) {
        CAPTURE(static_cast<int>(priority));
        IcaServer::Options options;
        options.priority = priority;
        EventLog log;
        play(IcaServer(options).draw(makeDrawing()).data(), log);
        CHECK(samePicture(log.last, plain.last));
    }
}

TEST_CASE("The session starts with the greeting and the modules") {
    EventLog log;
    ClientOptions options;
    options.screen = {1024, 768};
    options.colors = 16;
    options.clientName = "PC";
    const Played played = play(IcaServer({}).draw(makeDrawing()).data(), log, options);
    Bytes expected{0x7F, 0x7F, 'I', 'C', 'A', 0};
    for (const Bytes& record : describeModules({"PC", {1024, 768}, 16, 3 * 1024 * 1024}, Generation::Classic)) {
        expected.push_back(1);
        putNumber(expected, static_cast<std::uint32_t>(record.size()), 2);
        expected.insert(expected.end(), record.begin(), record.end());
    }
    // Accept the connection. MetaFrame stops if the client sends more before it starts.
    expected.insert(expected.end(), {4, 0, 0});
    CHECK(played.written == expected);
}

TEST_CASE("The records of the modules are correct") {
    const std::vector<Bytes> modules = describeModules({"PC", {800, 600}, 256, 1000}, Generation::Classic);
    for (std::size_t i = 0; i < modules.size(); ++i) {
        CHECK(readU16(modules[i].data()) == modules[i].size());
        CHECK(modules[i][kModuleIndex] == modules.size() - 1 - i);
    }
    // The commands have the same length as in the record of Citrix.
    CHECK(modules[5].size() == 168);
    CHECK(modules[6].size() == 148);
    // A long name does not make a long record.
    CHECK(describeModules({std::string(5000, 'x'), {800, 600}, 256, 1000}, Generation::Classic)[0].size() < 200);
}

TEST_CASE("The records for the modern servers are correct") {
    const ClientDescription client{"PC", {800, 600}, 1 << 24, 1000};
    const std::vector<Bytes> modules = describeModules(client, Generation::Modern);
    REQUIRE(modules.size() == describeModules(client, Generation::Classic).size());
    for (const Bytes& module : modules) CHECK(readU16(module.data()) == module.size());
    /** Get a list from the number of bytes and the position, which are in the record. */
    const auto list = [](const Bytes& record, std::size_t at) {
        const std::size_t length = readU16(record.data() + at);
        const std::size_t position = readU16(record.data() + at + 2);
        REQUIRE(position + length <= record.size());
        return Bytes(record.begin() + static_cast<long>(position),
                     record.begin() + static_cast<long>(position + length));
    };
    // The client can send the credentials, and has no special functions for pictures.
    CHECK(list(modules[5], 0x52) == Bytes{0, 1, 4, 0, 6, 0, 0x12, 0, 1, 0});
    CHECK(list(modules[6], 0xB0) == Bytes{0, 0, 4, 0});
    // The screen has 24 bits for each pixel, or 15 bits for all of the smaller numbers.
    constexpr std::size_t kColorBits = 0x3C;
    CHECK(modules[6][kColorBits] == 8);
    for (const int colors : {16, 256, 1 << 15}) {
        const auto other = describeModules({"PC", {800, 600}, colors, 1000}, Generation::Modern);
        CHECK(other[6][kColorBits] == 4);
    }
}

TEST_CASE("Only WinFrame has a maximum for the size of the screen") {
    /** Get the size of the session from the record of the picture channel. */
    const auto sizeFor = [](Size screen, Generation generation) {
        const Bytes picture = describeModules({"PC", screen, 256, 1000}, generation)[6];
        return Size{readU16(picture.data() + 0x44), readU16(picture.data() + 0x46)};
    };
    CHECK(sizeFor({1366, 768}, Generation::Classic) == Size{1366, 768});
    CHECK(sizeFor({3840, 2160}, Generation::Classic) == Size{1920, 1024});
    CHECK(sizeFor({3840, 2160}, Generation::Modern) == Size{3840, 2160});
}

TEST_CASE("A session with a modern server has full colors") {
    const ColorScript drawing = drawEachColorCommand({320, 200}, 24);
    EventLog plain;
    play(IcaServer({}).draw(drawing).data(), plain);
    CHECK(plain.last.size() == Size{320, 200});
    for (const bool protect : {false, true}) {
        CAPTURE(protect);
        IcaServer::Options server{protect, protect};
        server.modern = true;
        EventLog log;
        ClientOptions options;
        options.basicKey = kTestKey;
        const Played played = play(IcaServer(server).draw(drawing).data(), log, options);
        CHECK(played.result.reason == EndReason::ServerClosed);
        CHECK(samePicture(log.last, plain.last));
        // The client sends the newer records, and then the answer for the new screen.
        const Bytes record = describeModules({"SolidVNC", {800, 600}, 1 << 24, 3 * 1024 * 1024},
                                             Generation::Modern)[6];
        CHECK(std::search(played.written.begin(), played.written.end(), record.begin(),
                          record.end()) != played.written.end());
        const Bytes answer{0x3A, 5, 0, 0x15, 0x78, 0x56, 0x34, 0x12};
        const bool answered = std::search(played.written.begin(), played.written.end(), answer.begin(),
                                          answer.end()) != played.written.end();
        CHECK(answered != protect);
    }
}

TEST_CASE("The session sends the credentials when the server asks for them") {
    IcaServer::Options options;
    options.modern = true;
    IcaServer server(options);
    server.send(Bytes{0x44, 4, 0, 1, 1, 0, 0}).draw(makeDrawing());
    /** Sign in, and get the data that the client sent after the handshake. */
    const auto signIn = [&](const Credentials& credentials) {
        EventLog log;
        log.userName = credentials.userName;
        log.password = credentials.password;
        const Played played = play(server.data(), log);
        CHECK(played.result.reason == EndReason::ServerClosed);
        REQUIRE(log.requests.size() == 1);
        CHECK(log.requests[0]);
        const Bytes start{4, 0, 0};  // The client accepts the connection.
        const auto found = std::find_end(played.written.begin(), played.written.end(), start.begin(),
                                         start.end());
        REQUIRE(found != played.written.end());
        return Bytes(found + std::ssize(start), played.written.end());
    };
    // The buffer, the command, and the positions of the three texts.
    CHECK(signIn({"DOM\\me", "pw"}) ==
          Bytes{27, 0, 0x44, 24, 0, 2, 1, 12, 0, 0, 0, 15, 0, 0, 0, 19, 0, 0, 0,
                'm', 'e', 0, 'D', 'O', 'M', 0, 'p', 'w', 0});
    CHECK(signIn({"me", ""}) ==
          Bytes{20, 0, 0x44, 17, 0, 2, 1, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 'm', 'e', 0});

    EventLog log;
    log.password = std::nullopt;
    CHECK(play(server.data(), log).result.reason == EndReason::Cancelled);
}

TEST_CASE("The session sends the input") {
    Typist log;
    IcaServer server({});
    server.draw(makeDrawing());
    server.draw(DrawScript().fill({0, 0, 1, 1}, 3));
    auto stream = std::make_unique<ReplayStream>(server.data());
    const ReplayStream& replay = *stream;
    ica::ClientSession session(std::move(stream), log);
    bool sent = false;
    log.act = [&] { sent = session.sendKey('a', true) && session.sendPointer({160, 100}, 0); };
    session.run();
    REQUIRE(sent);
    const Bytes expected{2, 0, 0x0A, 0x1E, 6, 0, 0x0D, 0x66, 0x80, 0xA3, 0x80, 1};
    REQUIRE(replay.written().size() > expected.size());
    CHECK(Bytes(replay.written().end() - std::ssize(expected), replay.written().end()) == expected);
}

TEST_CASE("The session uses the other commands") {
    IcaServer server({});
    server.draw(makeDrawing());
    // A sound, text for a different channel, one byte for the picture, and the LEDs.
    server.send(Bytes{0x1B, 1, 2, 3, 4, 0x30, 3, 17, 1, 2, 0x2F, 9, 1, 0x37, 0x20, 0x30, 0});
    server.send(Bytes{5, 2, 1, 1});
    EventLog log;
    const Played played = play(server.data(), log);
    CHECK(played.result.reason == EndReason::ServerClosed);
    CHECK(played.result.message == "The Citrix server ended the session.");
    CHECK(log.bells == 1);
}

TEST_CASE("The session refuses incorrect servers") {
    EventLog log;
    CHECK(play({'R', 'F', 'B', ' ', '0', '0'}, log).result.reason == EndReason::ProtocolError);
    CHECK(play(IcaServer({}).send(Bytes{0x50}).data(), log).result.reason ==
          EndReason::ProtocolError);
    // A different message in the handshake.
    Bytes unknown(kGreeting.begin(), kGreeting.end());
    unknown.insert(unknown.end(), {9, 1, 0, 0});
    CHECK(play(unknown, log).result.reason == EndReason::Unsupported);
    // A screen that is too large.
    ClientOptions small;
    small.maxPixels = 1000;
    CHECK(play(IcaServer({}).draw(makeDrawing()).data(), log, small).result.reason ==
          EndReason::LimitExceeded);

    log.acceptSecurity = false;
    const Played played = play(IcaServer({}).draw(makeDrawing()).data(), log);
    CHECK(played.result.reason == EndReason::Cancelled);
    // The client did not accept the connection.
    CHECK(Bytes(played.written.end() - 3, played.written.end()) != Bytes{4, 0, 0});
}

TEST_CASE("The session accepts data that stops at each position") {
    IcaServer server({true, true});
    server.draw(makeDrawing());
    ClientOptions options;
    options.basicKey = kTestKey;
    for (std::size_t size = 0; size < server.data().size(); size += 7) {
        EventLog log;
        const Bytes part(server.data().begin(), server.data().begin() + static_cast<long>(size));
        REQUIRE(play(part, log, options).result.reason == EndReason::ServerClosed);
    }
}

TEST_CASE("The session examines its options") {
    EventLog log;
    ClientOptions options;
    options.colors = 8;
    CHECK_THROWS_AS(play({}, log, options), std::invalid_argument);
    options = {};
    options.screen = {0, 100};
    CHECK_THROWS_AS(play({}, log, options), std::invalid_argument);
}
