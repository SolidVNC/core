// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <span>

#include "mcs.h"
#include "rdp_server.h"
#include "solidvnc/base/recording.h"
#include "windows_text.h"

using namespace solidvnc;
using namespace solidvnc::test;
using namespace solidvnc::rdp;

namespace {

// The types of the messages, and the flags of an answer.
constexpr std::uint16_t kReady = 1;
constexpr std::uint16_t kFormats = 2;
constexpr std::uint16_t kFormatsAnswer = 3;
constexpr std::uint16_t kRequest = 4;
constexpr std::uint16_t kData = 5;
constexpr std::uint16_t kFunctions = 7;
constexpr std::uint16_t kSuccess = 1;
constexpr std::uint16_t kFailure = 2;

/** A message of the clipboard. */
struct Message {
    std::uint16_t type;
    std::uint16_t flags;
    Bytes contents;

    bool operator==(const Message&) const = default;
};

/**
 * Get the clipboard messages from the data of a client.
 * @param data  The data of a PlainRdpSession.
 */
std::vector<Message> clipboardMessages(ByteView data) {
    std::vector<Message> messages;
    Bytes joined;
    PduReader in(data);
    while (in.left() > 0) {
        if (in.u8() != 3) {  // An input packet has 2 bytes for its length.
            in.skip((in.big16() & 0x7FFF) - 3);
            continue;
        }
        in.skip(1);
        PduReader packet = in.part(in.big16() - 4);
        packet.skip(3);
        if (packet.u8() != 0x64) continue;
        packet.skip(2);
        if (packet.big16() != kRdpClipboard) continue;
        packet.skip(3);
        const std::uint32_t total = packet.u32();
        const std::uint32_t flags = packet.u32();
        CHECK(packet.left() <= 1600);
        CHECK(((flags & 1) != 0) == joined.empty());
        joined.insert(joined.end(), packet.rest().begin(), packet.rest().end());
        CHECK(((flags & 2) != 0) == (joined.size() == total));
        if (!(flags & 2)) continue;
        PduReader message(joined);
        const std::uint16_t type = message.u16();
        const std::uint16_t result = message.u16();
        const std::uint32_t size = message.u32();
        CHECK(size == message.left());
        messages.push_back({type, result, {message.rest().begin(), message.rest().end()}});
        joined.clear();
    }
    return messages;
}

/** Offers one text when the clipboard is ready, and keeps the texts of the server. */
class Viewer final : public SessionListener {
public:
    void onClipboard(const std::string& text) override { texts.push_back(text); }
    void onBell() override { sent = session->sendClipboard(offer); }

    Session* session = nullptr;
    std::string offer;
    bool sent = false;
    std::vector<std::string> texts;
};

/**
 * Operate a session.
 * @param server   The server. A beep tells the viewer to send its text.
 * @param viewer   Receives the events.
 * @param options  The settings.
 * @return The clipboard messages of the client.
 */
std::vector<Message> play(const RdpServer& server, Viewer& viewer, const ClientOptions& options = {}) {
    auto stream = std::make_unique<ReplayStream>(server.data());
    const ReplayStream& replay = *stream;
    PlainRdpSession session(std::move(stream), viewer, options);
    viewer.session = &session;
    CHECK(session.run().reason == EndReason::ServerClosed);
    return clipboardMessages(replay.written());
}

/**
 * Make the message with the functions of a computer.
 * @param flags  The flags: 2 for long names.
 */
Bytes functions(std::uint8_t flags) { return {1, 0, 0, 0, 1, 0, 12, 0, 2, 0, 0, 0, flags, 0, 0, 0}; }

const PduWriter kBeep = PduWriter().zeros(8);
const Bytes kTextNumber{13, 0, 0, 0};

}  // namespace

TEST_CASE("The clipboard text of Windows has UTF-16 units and CR LF") {
    CHECK(toWindowsText("a\nb") ==
          std::vector<std::uint8_t>{'a', 0, '\r', 0, '\n', 0, 'b', 0, 0, 0});
    // CR LF does not get a second CR.
    CHECK(toWindowsText("\r\n") == std::vector<std::uint8_t>{'\r', 0, '\n', 0, 0, 0});
    CHECK(toWindowsText("") == std::vector<std::uint8_t>{0, 0});
}

TEST_CASE("Clipboard text is the same after a change to Windows and back") {
    for (const std::string text : {"", "one\ntwo\n", "\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80"}) {
        const std::vector<std::uint8_t> data = toWindowsText(text);
        CHECK(fromWindowsText(data) == text);
    }
    // The last byte has no second half, and there is no 0 at the end.
    const std::uint8_t odd[] = {'x', 0, 'y'};
    CHECK(fromWindowsText(odd) == "x");
}

TEST_CASE("An RDP client gets the clipboard text of the server") {
    // A data type with the name "A" comes before the text.
    PduWriter longList;
    longList.le32(0xC001).le16('A').le16(0).le32(13).le16(0);
    PduWriter shortList;
    shortList.le32(0xC001).le16('A').zeros(30).le32(13).zeros(32);
    const std::string text(5000, 'x');
    for (const bool longNames : {true, false}) {
        RdpServer server({10, 10}, 32);
        if (longNames) server.sendClipboard(kFunctions, 0, functions(2));
        server.sendClipboard(kReady, 0, {});
        server.sendClipboard(kFormats, 0, longNames ? longList.data() : shortList.data());
        server.sendClipboard(kData, kSuccess, toWindowsText(text + "\n"));
        server.sendClipboard(kData, kFailure, {});
        Viewer viewer;
        const std::vector<Message> expected{{kFunctions, 0, functions(2)},
                                            {kFormats, 0, {}},
                                            {kFormatsAnswer, kSuccess, {}},
                                            {kRequest, 0, kTextNumber}};
        CHECK(play(server, viewer) == expected);
        CHECK(viewer.texts == std::vector{text + "\n"});
    }
}

TEST_CASE("An RDP client gives its clipboard text to the server") {
    RdpServer server({10, 10}, 32);
    server.sendClipboard(kFunctions, 0, functions(2)).sendClipboard(kReady, 0, {});
    server.sendClipboard(kRequest, 0, kTextNumber);  // There is no text yet.
    server.sendData(ShareDataType::PlaySound, kBeep);
    server.sendClipboard(kRequest, 0, kTextNumber);
    server.sendClipboard(kRequest, 0, Bytes{1, 0, 0, 0});
    Viewer viewer;
    viewer.offer = std::string(3000, 'y') + "\n";
    const std::vector<Message> messages = play(server, viewer);
    CHECK(viewer.sent);
    REQUIRE(messages.size() == 6);
    CHECK(messages[2] == Message{kData, kFailure, {}});
    CHECK(messages[3] == Message{kFormats, 0, {13, 0, 0, 0, 0, 0}});
    CHECK(messages[4] == Message{kData, kSuccess, toWindowsText(viewer.offer)});
    CHECK(messages[5] == Message{kData, kFailure, {}});
}

TEST_CASE("An RDP client asks for the clipboard channel with its full name") {
    ClientDescription client;
    client.channels = {"cliprdr"};
    const Bytes message = makeConnectInitial(client);
    const Bytes expected{3, 0xC0, 20, 0, 1, 0, 0, 0, 'c', 'l', 'i', 'p', 'r', 'd', 'r', 0};
    CHECK(std::search(message.begin(), message.end(), expected.begin(), expected.end()) !=
          message.end());
}

TEST_CASE("An RDP session has no clipboard before the server is ready") {
    Viewer viewer;
    CHECK(play(RdpServer({10, 10}, 32).sendData(ShareDataType::PlaySound, kBeep), viewer).empty());
    CHECK_FALSE(viewer.sent);
}

TEST_CASE("An RDP client ignores a clipboard text that is too long") {
    ClientOptions options;
    options.maxClipboard = 100'000;
    RdpServer server({10, 10}, 32);
    server.sendClipboard(kReady, 0, {});
    server.sendClipboard(kData, kSuccess, Bytes(100'002, 'z'));
    server.sendClipboard(kData, kSuccess, Bytes(200'000, 'z'));
    server.sendClipboard(kData, kSuccess, toWindowsText("next"));
    Viewer viewer;
    play(server, viewer, options);
    CHECK(viewer.texts == std::vector<std::string>{"next"});
}

TEST_CASE("An RDP session refuses incorrect data of a virtual channel") {
    const auto reasonOf = [](RdpServer& server) {
        Viewer viewer;
        PlainRdpSession session(std::make_unique<ReplayStream>(server.data()), viewer);
        return session.run().reason;
    };
    RdpServer short1({10, 10}, 32);
    CHECK(reasonOf(short1.sendVirtual(kRdpClipboard, Bytes{1, 0})) == EndReason::ProtocolError);
    RdpServer names({10, 10}, 32);
    CHECK(reasonOf(names.sendClipboard(kFormats, 0, Bytes{1, 0, 0, 0, 1})) ==
          EndReason::ProtocolError);
}
