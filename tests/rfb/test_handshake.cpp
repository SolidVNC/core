// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <string>
#include <string_view>

#include "des.h"
#include "fake_server.h"
#include "security.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/**
 * Get a part of the client data as text.
 * @param played  The result of the session.
 * @param start   The first byte.
 * @param length  The number of bytes.
 */
std::string written(const Played& played, std::size_t start, std::size_t length) {
    return std::string(played.written.begin(), played.written.end()).substr(start, length);
}

}  // namespace

TEST_CASE("DES gives the values of the published examples") {
    struct Example {
        std::array<std::uint8_t, 8> key, plain, cipher;
    };
    const Example examples[] = {
        {{0x13, 0x34, 0x57, 0x79, 0x9B, 0xBC, 0xDF, 0xF1},
         {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF},
         {0x85, 0xE8, 0x13, 0x54, 0x0F, 0x0A, 0xB4, 0x05}},
        {{0x0E, 0x32, 0x92, 0x32, 0xEA, 0x6D, 0x0D, 0x73},
         {0x87, 0x87, 0x87, 0x87, 0x87, 0x87, 0x87, 0x87},
         {0, 0, 0, 0, 0, 0, 0, 0}},
    };
    for (const Example& example : examples) {
        auto block = example.plain;
        rfb::Des(example.key).encrypt(block);
        CHECK(block == example.cipher);
    }
}

TEST_CASE("The client answers with a version that the server knows") {
    struct Example {
        const char* server;
        const char* client;
    };
    const Example examples[] = {
        {"RFB 003.003\n", "RFB 003.003\n"}, {"RFB 003.005\n", "RFB 003.003\n"},
        {"RFB 003.007\n", "RFB 003.007\n"}, {"RFB 003.008\n", "RFB 003.008\n"},
        {"RFB 003.889\n", "RFB 003.008\n"}, {"RFB 005.000\n", "RFB 003.008\n"},
    };
    for (const Example& example : examples) {
        CAPTURE(example.server);
        ServerScript server;
        server.text(example.server);
        const std::string_view answer = example.client;
        if (answer == "RFB 003.003\n") server.u32(1);
        if (answer == "RFB 003.007\n") server.u8(1).u8(1);
        if (answer == "RFB 003.008\n") server.u8(1).u8(1).u32(0);
        server.init({8, 8}, "name");
        EventLog log;
        const Played played = playScript(server.data(), log);
        CHECK(played.result.reason == EndReason::ServerClosed);
        CHECK(written(played, 0, 12) == answer);
        CHECK(log.names == std::vector<std::string>{"name"});
        CHECK(log.states.back() == SessionState::Ended);
    }
}

TEST_CASE("The client refuses servers that do not use VNC") {
    EventLog log;
    const auto reason = [&](std::string_view text) {
        ServerScript server;
        server.text(text);
        return playScript(server.data(), log).result.reason;
    };
    CHECK(reason("SSH-2.0-OpenSSH\r\n") == EndReason::ProtocolError);
    CHECK(reason("RFB 003x008\n") == EndReason::ProtocolError);
    CHECK(reason("RFB 002.000\n") == EndReason::Unsupported);
    CHECK(reason("RFB") == EndReason::ServerClosed);
}

TEST_CASE("The client reports the reason of a refusal") {
    EventLog log;
    ServerScript server;
    SUBCASE("Version 3.3") { server.text("RFB 003.003\n").u32(0); }
    SUBCASE("Version 3.8") { server.text("RFB 003.008\n").u8(0); }
    server.u32(4).text("Full").pad(100);
    const Played played = playScript(server.data(), log);
    CHECK(played.result.reason == EndReason::Refused);
    CHECK(played.result.message == "Full");
}

TEST_CASE("The client stops when there is no common security method") {
    EventLog log;
    ServerScript server;
    server.text("RFB 003.008\n").u8(2).u8(30).u8(35);
    CHECK(playScript(server.data(), log).result.reason == EndReason::Unsupported);
}

TEST_CASE("The VNC password goes to the server as a DES answer") {
    ServerScript server;
    server.text("RFB 003.008\n").u8(2).u8(16).u8(2);
    for (std::uint8_t i = 0; i < 16; ++i) server.u8(i);
    EventLog log;

    SUBCASE("Correct password") {
        log.password = "password-that-is-long";
        server.u32(0);
        server.init({8, 8});
        const Played played = playScript(server.data(), log);
        CHECK(played.result.reason == EndReason::ServerClosed);
        REQUIRE(log.security.size() == 1);
        CHECK(log.security[0].weakPassword);
        CHECK(log.security[0].encryptionBits == 0);
        // OpenSSL gave this answer (des-ecb) for the key 0E86CECEEEF64E26,
        // which is "password" with the bits of each byte reversed.
        const std::string answer = "\xB8\x66\x92\x41\x25\xC8\xEE\xBB"
                                   "\x9D\xEB\xC1\xDB\x61\xC5\x38\xE2";
        CHECK(written(played, 12, 1) == "\x02");
        CHECK(written(played, 13, 16) == answer);
    }
    SUBCASE("Wrong password") {
        log.password = "wrong";
        server.u32(1).u32(6).text("Denied");
        const Played played = playScript(server.data(), log);
        CHECK(played.result.reason == EndReason::AuthenticationFailed);
        CHECK(played.result.message == "Denied");
    }
    SUBCASE("No password") {
        CHECK(playScript(server.data(), log).result.reason == EndReason::Cancelled);
    }
    SUBCASE("The user does not accept the method") {
        log.acceptSecurity = false;
        const Played played = playScript(server.data(), log);
        CHECK(played.result.reason == EndReason::Cancelled);
        CHECK(played.written.size() == 12);
    }
}
