// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <memory>
#include <string_view>

#include "rdp_server.h"
#include "solidvnc/base/recording.h"

using namespace solidvnc;
using namespace solidvnc::test;
using namespace solidvnc::rdp;

namespace {

constexpr std::string_view kDisplay = "Microsoft::Windows::RDS::DisplayControl";

/** Asks for a new size when the server beeps. */
class Viewer final : public SessionListener {
public:
    void onBell() override { results.push_back(session->requestDesktopSize({1001, 100})); }

    Session* session = nullptr;
    std::vector<bool> results;
};

/** The result of a session. */
struct Result {
    Viewer viewer;
    EndReason reason = EndReason::InternalError;
    std::vector<Bytes> answers;  ///< The messages of the client.
};

/**
 * Operate a session.
 * @param server  The server.
 */
std::unique_ptr<Result> play(const RdpServer& server) {
    auto stream = std::make_unique<ReplayStream>(server.data());
    const ReplayStream& replay = *stream;
    auto result = std::make_unique<Result>();
    PlainRdpSession session(std::move(stream), result->viewer);
    result->viewer.session = &session;
    result->reason = session.run().reason;
    result->answers = virtualMessages(replay.written(), kRdpDynamic);
    return result;
}

/**
 * Make the message that opens a channel with the number 7.
 * @param name  The name.
 */
Bytes makeCreate(std::string_view name) {
    PduWriter out;
    out.add({0x10, 7}).text(name).u8(0);
    return {out.data().begin(), out.data().end()};
}

/** Make a server that opens the display channel in two parts. */
RdpServer openDisplay() {
    RdpServer server({10, 10}, 32);
    server.sendVirtual(kRdpDynamic, Bytes{0x58, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    server.sendVirtual(kRdpDynamic, makeCreate(kDisplay));
    server.sendVirtual(kRdpDynamic, Bytes{0x20, 7, 20, 5, 0, 0, 0, 20, 0, 0, 0});
    server.sendVirtual(kRdpDynamic, Bytes{0x30, 7, 1, 0, 0, 0, 0, 16, 0, 0, 0, 16, 0, 0});
    return server;
}

const PduWriter kBeep = PduWriter().zeros(8);

}  // namespace

TEST_CASE("An RDP client asks for a new size of the screen") {
    RdpServer server = openDisplay();
    server.sendData(ShareDataType::PlaySound, kBeep);
    server.sendVirtual(kRdpDynamic, Bytes{0x40, 7});
    server.sendData(ShareDataType::PlaySound, kBeep);
    const auto result = play(server);
    CHECK(result->reason == EndReason::ServerClosed);
    CHECK(result->viewer.results == std::vector<bool>{true, false});
    REQUIRE(result->answers.size() == 4);
    CHECK(result->answers[0] == Bytes{0x58, 0, 2, 0});
    CHECK(result->answers[1] == Bytes{0x10, 7, 0, 0, 0, 0});
    PduWriter layout;
    layout.add({0x30, 7});
    // The width is even, and the height has the minimum.
    for (const std::uint32_t value : {2, 56, 40, 1, 1, 0, 0, 1000, 200, 0, 0, 0, 100, 100}) {
        layout.le32(value);
    }
    CHECK(result->answers[2] == Bytes(layout.data().begin(), layout.data().end()));
    CHECK(result->answers[3] == Bytes{0x40, 7});
}

TEST_CASE("An RDP client refuses the dynamic channels that it does not have") {
    RdpServer server({10, 10}, 32);
    server.sendVirtual(kRdpDynamic, makeCreate("Other"));
    server.sendVirtual(kRdpDynamic, Bytes{0x30, 7, 1, 2, 3});  // The client ignores this data.
    server.sendVirtual(kRdpDynamic, Bytes{0x40, 7});
    const auto result = play(server);
    CHECK(result->reason == EndReason::ServerClosed);
    CHECK(result->answers == std::vector<Bytes>{{0x10, 7, 1, 0, 0, 0xC0}});
}

TEST_CASE("An RDP client uses the small size for the numbers of the dynamic channels") {
    RdpServer server({10, 10}, 32);
    server.sendVirtual(kRdpDynamic, Bytes{0x11, 0x34, 0x12, 'A', 0});
    server.sendVirtual(kRdpDynamic, Bytes{0x12, 1, 2, 3, 4, 'A', 0});
    CHECK(play(server)->answers == std::vector<Bytes>{{0x11, 0x34, 0x12, 1, 0, 0, 0xC0},
                                                      {0x12, 1, 2, 3, 4, 1, 0, 0, 0xC0}});
}

TEST_CASE("An RDP client refuses incorrect data of the dynamic channels") {
    for (const Bytes& message :
         {Bytes{0x20, 7, 0}, Bytes{0x20, 7, 1, 2, 3}, Bytes{0x60, 7}, Bytes{0x30}, Bytes{0x30, 7, 1}}) {
        CHECK(play(openDisplay().sendVirtual(kRdpDynamic, message))->reason ==
              EndReason::ProtocolError);
    }
    CHECK(play(openDisplay().sendVirtual(kRdpDynamic, Bytes{0x28, 7, 0, 0, 0, 1, 5}))->reason ==
          EndReason::LimitExceeded);
}
