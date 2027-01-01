// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <memory>
#include <thread>

#include "pipe.h"
#include "rdp_server.h"
#include "screens.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/rdp/native_session.h"
#include "solidvnc/tls/tls_stream.h"

using namespace solidvnc;
using namespace solidvnc::test;
using rdp::PduWriter;
using rdp::ShareDataType;

namespace {

/** Keeps the events of a session. */
class Viewer final : public SessionListener {
public:
    bool onSecurity(const SecurityInfo& info) override {
        security = info;
        return true;
    }
    bool onIdentity(const ServerIdentity& identity) override {
        fingerprint = identity.fingerprint;
        return accept;
    }
    std::optional<Credentials> onCredentials(const CredentialRequest&) override {
        return Credentials{"user", "password"};
    }
    void onUpdate(const Framebuffer& image, const std::vector<Rect>& damage) override {
        for (const Rect& area : damage) CHECK(area.fitsIn(image.size()));
        picture = image;
    }
    void onLayoutChanged(Size size, const std::vector<Monitor>&) override { sizes.push_back(size); }
    void onCursor(const CursorImage& cursor) override { cursors.push_back(cursor); }
    void onBell() override { ++bells; }

    bool accept = true;
    SecurityInfo security;
    std::string fingerprint;
    Framebuffer picture;
    std::vector<Size> sizes;
    std::vector<CursorImage> cursors;
    int bells = 0;
};

/**
 * Operate a session with the data of a server.
 * @param server  The server.
 * @param viewer  Receives the events.
 */
SessionResult play(const RdpServer& server, Viewer& viewer) {
    PlainRdpSession session(std::make_unique<ReplayStream>(server.data()), viewer);
    return session.run();
}

/** Make the message that tells why the server stops. */
PduWriter errorInfo(std::uint32_t code) {
    PduWriter out;
    out.le32(code);
    return out;
}

}  // namespace

TEST_CASE("An RDP session shows the pictures of the server") {
    const Size size{200, 150};
    for (const int bits : kRdpColorBits) {
        CAPTURE(bits);
        const Framebuffer expected = reduceColors(textScreen(size), bits);
        Viewer viewer;
        const SessionResult result = play(RdpServer(size, bits).draw(expected), viewer);
        CHECK(result.reason == EndReason::ServerClosed);
        CHECK(viewer.sizes == std::vector{size});
        REQUIRE(viewer.picture.size() == size);
        CHECK(samePicture(viewer.picture, expected));
    }
}

TEST_CASE("An RDP session joins the parts of a large update") {
    const Size size{64, 64};
    const Framebuffer expected = photoScreen(size);
    const rdp::Bytes bitmap = encodeBitmap(expected, {0, 0, 64, 64}, 32, false);
    PduWriter update;
    update.le16(1).le16(1);
    for (const std::uint32_t value : {0, 0, 63, 63, 64, 64, 32, 0}) update.le16(value);
    update.le16(static_cast<std::uint32_t>(bitmap.size())).add(bitmap);
    Viewer viewer;
    play(RdpServer(size, 32).sendFast(1, update.data(), 1000), viewer);
    REQUIRE(viewer.picture.size() == size);
    CHECK(samePicture(viewer.picture, expected));
}

TEST_CASE("An RDP server can change the size of the screen") {
    Viewer viewer;
    RdpServer server({100, 50}, 24);
    server.draw(gradientScreen({100, 50}));
    server.send(PduWriter().le16(6).le16(0x16).le16(1003)).activate({60, 80});
    const Framebuffer expected = photoScreen({60, 80});
    CHECK(play(server.draw(expected), viewer).reason == EndReason::ServerClosed);
    CHECK(viewer.sizes == std::vector{Size{100, 50}, Size{60, 80}});
    REQUIRE(viewer.picture.size() == Size{60, 80});
    CHECK(samePicture(viewer.picture, expected));
}

TEST_CASE("An RDP session shows the mouse pointers") {
    RdpServer server({10, 10}, 32);
    PduWriter shape;
    // 2 x 2 pixels with 24 bits, in the cache as number 3. The bottom row is the first one.
    shape.le16(3).le16(1).le16(0).le16(2).le16(2).le16(4).le16(12);
    shape.add({1, 2, 3, 0, 0, 0}).add({0xFF, 0xFF, 0xFF, 4, 5, 6}).add({0x40, 0, 0x80, 0});
    server.sendFast(9, shape.data()).sendFast(5, {}).sendFast(10, PduWriter().le16(3).data());
    server.sendFast(6, {}).sendData(ShareDataType::PlaySound, PduWriter().zeros(8));
    PduWriter alpha;
    alpha.le16(32).le16(4).le16(0).le16(0).le16(1).le16(1).le16(0).le16(4).add({9, 8, 7, 0xFF});
    server.sendFast(11, alpha.data());

    Viewer viewer;
    CHECK(play(server, viewer).reason == EndReason::ServerClosed);
    REQUIRE(viewer.cursors.size() == 5);
    const CursorImage expected{
        {2, 2}, {1, 0}, {0xFF000000, 0xFF060504, 0xFF030201, 0}};
    CHECK(viewer.cursors[0] == expected);
    CHECK(viewer.cursors[1] == CursorImage{});
    CHECK(viewer.cursors[2] == expected);
    CHECK_FALSE(viewer.cursors[3].pixels.empty());
    CHECK(viewer.cursors[4] == CursorImage{{1, 1}, {0, 0}, {0xFF070809}});
    CHECK(viewer.bells == 1);
}

TEST_CASE("An RDP session tells why the server stops") {
    const std::pair<std::uint32_t, EndReason> known[] = {{5, EndReason::ServerClosed},
                                                         {7, EndReason::Refused},
                                                         {9, EndReason::AuthenticationFailed},
                                                         {12345, EndReason::ServerClosed}};
    for (const auto& [code, reason] : known) {
        Viewer viewer;
        RdpServer server({10, 10}, 32);
        const SessionResult result =
            play(server.sendData(ShareDataType::ErrorInfo, errorInfo(code)), viewer);
        CHECK(result.reason == reason);
        CHECK(result.message != "The server closed the connection.");
    }
}

TEST_CASE("An RDP session refuses incorrect data") {
    const auto reasonOf = [](RdpServer& server) {
        Viewer viewer;
        return play(server, viewer).reason;
    };
    RdpServer drawing({10, 10}, 32);
    CHECK(reasonOf(drawing.sendFast(0, PduWriter().le16(1).add({9, 1, 2, 3, 4, 5}).data())) ==
          EndReason::ProtocolError);
    RdpServer pointer({10, 10}, 32);
    CHECK(reasonOf(pointer.sendFast(10, PduWriter().le16(99).data())) == EndReason::ProtocolError);
    RdpServer large({10, 10}, 32);
    CHECK(reasonOf(large.activate({65000, 65000})) == EndReason::LimitExceeded);
    RdpServer other({10, 10}, 32);
    CHECK(reasonOf(other.send(PduWriter().le16(8).le16(0x1A).le16(1).le16(0))) ==
          EndReason::Unsupported);
    // xrdp sends its colors as a drawing command, which does not draw.
    RdpServer colors({10, 10}, 32);
    PduWriter table;
    table.le16(1).u8(3).pad(0);
    table.le16(3).le16(0).u8(1).pad(10);
    CHECK(reasonOf(colors.sendFast(0, table.data())) == EndReason::ServerClosed);
}

TEST_CASE("The RDP input packets have the format of the specification") {
    using Kind = rdp::Key::Kind;
    CHECK(rdp::makeKeyPacket({{{Kind::Position, 0x14D}, true}}) ==
          rdp::Bytes{0x04, 0x80, 5, 0x02, 0x4D});
    CHECK(rdp::makeKeyPacket({{{Kind::Character, 0x20AC}, false}}) ==
          rdp::Bytes{0x04, 0x80, 6, 0x81, 0xAC, 0x20});
    CHECK(rdp::makeKeyPacket({{{Kind::Pause, 0}, true}}) ==
          rdp::Bytes{0x10, 0x80, 11, 4, 0x1D, 0, 0x45, 5, 0x1D, 1, 0x45});
    CHECK(rdp::makeMousePacket({{0x9000, 5, 0x106}}) ==
          rdp::Bytes{0x04, 0x80, 10, 0x20, 0, 0x90, 5, 0, 6, 1});
    CHECK(rdp::makeLockPacket() == rdp::Bytes{0x04, 0x80, 4, 0x62});
}

namespace {

/** The result of a session with an RDP server that has TLS. */
struct SecureResult {
    Viewer viewer;
    SessionResult session;
    std::string fingerprint;
};

/**
 * Operate a full session with a server that has TLS and no NLA.
 * @param accept  True if the user accepts the certificate.
 * @param answer  The answer to the first message of the client.
 */
std::unique_ptr<SecureResult> connectSecurely(bool accept, const rdp::Bytes& answer) {
    auto result = std::make_unique<SecureResult>();
    result->viewer.accept = accept;
    const tls::Credentials credentials = tls::Credentials::generate("server");
    result->fingerprint = credentials.identity().fingerprint;
    auto [client, server] = makePipe();
    std::thread thread([&, stream = std::move(server)]() mutable {
        try {
            std::array<std::uint8_t, 19> request;
            std::size_t count = 0;
            while (count < request.size()) {
                const std::size_t more = stream->readSome(std::span(request).subspan(count));
                if (more == 0) return;
                count += more;
            }
            stream->write(answer);
            const auto secure = tls::TlsStream::accept(*stream, credentials);
            secure->write(RdpServer({40, 30}, 16).draw(reduceColors(textScreen({40, 30}), 16)).data());
            // Read until the client sent its last message of the start.
            std::array<std::uint8_t, 4096> buffer;
            std::size_t total = 0;
            while (total < 1000) {
                const std::size_t more = secure->readSome(buffer);
                if (more == 0) break;
                total += more;
            }
        } catch (const Error&) {
            // The client refused the server.
        }
        stream.reset();
    });
    rdp::NativeSession session(std::move(client), "server", result->viewer);
    result->session = session.run();
    thread.join();
    return result;
}

/** Make the answer of a server about its security. */
rdp::Bytes securityAnswer(std::uint8_t type, std::uint8_t value) {
    return {3, 0, 0, 19, 14, 0xD0, 0, 0, 0, 0, 0, type, 0, 8, 0, value, 0, 0, 0};
}

}  // namespace

TEST_CASE("An RDP session starts the encryption and shows the certificate") {
    const auto result = connectSecurely(true, securityAnswer(2, 1));
    CHECK(result->session.reason == EndReason::ServerClosed);
    CHECK(result->viewer.fingerprint == result->fingerprint);
    CHECK(result->viewer.security.encryptionBits == 256);
    REQUIRE(result->viewer.picture.size() == Size{40, 30});
    CHECK(samePicture(result->viewer.picture, reduceColors(textScreen({40, 30}), 16)));
}

TEST_CASE("An RDP session stops if the user refuses the certificate") {
    const auto result = connectSecurely(false, securityAnswer(2, 1));
    CHECK(result->session.reason == EndReason::Cancelled);
    CHECK(result->viewer.sizes.empty());
}

TEST_CASE("An RDP session refuses a server without safe encryption") {
    for (const rdp::Bytes& answer :
         {securityAnswer(2, 0), securityAnswer(3, 2), rdp::Bytes{3, 0, 0, 11, 6, 0xD0, 0, 0, 0, 0, 0}}) {
        const auto result = connectSecurely(true, answer);
        CHECK(result->session.reason == EndReason::Unsupported);
    }
    CHECK(connectSecurely(true, rdp::Bytes(19, 'x'))->session.reason == EndReason::ProtocolError);
}
