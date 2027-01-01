// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <cstdlib>
#include <memory>

#include "clear_codec.h"
#include "graphics_server.h"
#include "remote_fx.h"
#include "screens.h"
#include "solidvnc/base/recording.h"

using namespace solidvnc;
using namespace solidvnc::test;
using namespace solidvnc::rdp;

namespace {

using Command = GraphicsCommand;

constexpr Size kSize{100, 70};

/** Keeps the last picture, and counts the updates. */
class Viewer final : public SessionListener {
public:
    void onUpdate(const Framebuffer& screen, const std::vector<Rect>& damage) override {
        picture = screen;
        areas.push_back(damage);
    }

    Framebuffer picture;
    std::vector<std::vector<Rect>> areas;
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
    ClientOptions options;
    options.maxPixels = 200 * 200;
    PlainRdpSession session(std::move(stream), result->viewer, options);
    result->reason = session.run().reason;
    result->answers = virtualMessages(replay.written(), kRdpDynamic);
    return result;
}

/**
 * Get the largest difference between two pictures, in one color of a pixel.
 * @param a  A picture.
 * @param b  A picture.
 */
int difference(const Framebuffer& a, const Framebuffer& b) {
    REQUIRE(a.size() == b.size());
    int largest = 0;
    for (int y = 0; y < a.size().height; ++y) {
        for (int x = 0; x < a.size().width; ++x) {
            for (int shift = 0; shift < 24; shift += 8) {
                largest = std::max(largest, std::abs(static_cast<int>(a.row(y)[x] >> shift & 0xFF) -
                                                     static_cast<int>(b.row(y)[x] >> shift & 0xFF)));
            }
        }
    }
    return largest;
}

/** A session with an open graphics pipeline. */
struct Pipeline {
    RdpServer server{kSize, 32};
    GraphicsServer graphics{server, kSize};

    /** Get the cause of the end. */
    EndReason reason() const { return play(server)->reason; }
};

}  // namespace

TEST_CASE("An RDP client draws each encoding of the graphics pipeline") {
    for (const auto& [name, encoding] : kGraphicsEncodings) {
        CAPTURE(name);
        const bool exact =
            encoding != GraphicsEncoding::RemoteFx && encoding != GraphicsEncoding::Progressive;
        for (const Framebuffer& picture : {textScreen(kSize), photoScreen(kSize)}) {
            Pipeline pipeline;
            pipeline.graphics.draw(picture, encoding);
            const auto result = play(pipeline.server);
            CHECK(result->reason == EndReason::ServerClosed);
            CHECK(difference(result->viewer.picture, picture) <= (exact ? 0 : 40));
            REQUIRE(result->answers.size() == 3);
            CHECK(result->answers[1] == Bytes{0x30, 8, 18, 0, 0, 0, 22, 0, 0, 0, 1, 0, 4, 0, 8, 0, 4,
                                              0, 0, 0, 0, 0, 0, 0});
            CHECK(result->answers[2] == Bytes{0x30, 8, 13, 0, 0, 0, 20, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0,
                                              0, 1, 0, 0, 0});
        }
    }
}

TEST_CASE("Progressive RemoteFX makes a picture better") {
    const Framebuffer picture = photoScreen(kSize);
    for (const auto layout : {BandLayout::Usual, BandLayout::Extended}) {
        int last = 256;
        for (const int steps : {0, 1, 2}) {
            ProgressiveEncoder encoder(layout);
            Pipeline pipeline;
            pipeline.graphics.start().drawProgressive(1, encoder.start(picture, 6));
            if (steps > 0) pipeline.graphics.drawProgressive(1, encoder.upgrade(3));
            if (steps > 1) pipeline.graphics.drawProgressive(1, encoder.upgrade(0));
            pipeline.graphics.end();
            const auto result = play(pipeline.server);
            CHECK(result->reason == EndReason::ServerClosed);
            const int now = difference(result->viewer.picture, picture);
            CHECK(now < last);
            last = now;
        }
        CHECK(last <= 40);
    }
}

TEST_CASE("An RDP client keeps more than one progressive picture") {
    const Framebuffer picture = photoScreen(kSize);
    ProgressiveEncoder first(BandLayout::Extended);
    ProgressiveEncoder second(BandLayout::Extended);
    Pipeline pipeline;
    GraphicsServer& graphics = pipeline.graphics;
    graphics.start().drawProgressive(1, first.start(textScreen(kSize), 4), 1);
    graphics.drawProgressive(1, second.start(picture, 4), 2);
    graphics.send(Command::DeleteProgressive, {1, 1, 0});
    graphics.drawProgressive(1, second.upgrade(0), 2).end();
    const auto result = play(pipeline.server);
    CHECK(result->reason == EndReason::ServerClosed);
    CHECK(difference(result->viewer.picture, picture) <= 40);

    graphics.drawProgressive(1, first.upgrade(0), 1);  // The client deleted this picture.
    CHECK(pipeline.reason() == EndReason::ProtocolError);

    Pipeline many;  // All of the pictures together have a limit.
    const Bytes data = second.start(picture, 4);
    for (int i = 0; i < 300; ++i) many.graphics.drawProgressive(1, data, i);
    CHECK(many.reason() == EndReason::LimitExceeded);
}

TEST_CASE("An RDP client copies parts of surfaces and uses them again") {
    Pipeline pipeline;
    GraphicsServer& graphics = pipeline.graphics;
    graphics.draw(textScreen(kSize), GraphicsEncoding::Plain).start();
    graphics.send(Command::CreateSurface, {2, 20, 20}, Bytes{0x20});
    // Two areas in blue and green, on a surface that is not visible.
    graphics.send(Command::Fill, {2, 0x00FF, 0, 1, 0, 0, 20, 20});
    graphics.send(Command::Fill, {2, static_cast<int>(0xFF00), 0, 1, 5, 5, 10, 10});
    // The second position is partly outside.
    graphics.send(Command::CopySurface, {2, 1, 0, 0, 20, 20, 2, 10, 10, 90, 60});
    graphics.send(Command::Store, {2, 0, 0, 0, 0, 7, 4, 4, 11, 11});
    graphics.send(Command::DeleteSurface, {2});
    graphics.send(Command::Restore, {7, 1, 2, 50, 30, 98, 0});
    graphics.send(Command::RemoveStored, {7});
    // The two areas of this copy have the same surface.
    graphics.send(Command::CopySurface, {1, 1, 10, 10, 30, 30, 1, 12, 13}).end();

    Framebuffer expected = textScreen(kSize);
    expected.fill({10, 10, 20, 20}, 0xFF);
    expected.fill({15, 15, 5, 5}, 0xFF00);
    expected.fill({90, 60, 10, 10}, 0xFF);
    expected.fill({95, 65, 5, 5}, 0xFF00);
    expected.fill({50, 30, 7, 7}, 0xFF);
    expected.fill({51, 31, 5, 5}, 0xFF00);
    expected.fill({98, 0, 2, 7}, 0xFF);
    expected.fill({99, 1, 1, 5}, 0xFF00);
    expected.copy({12, 13, 20, 20}, {10, 10});
    const auto result = play(pipeline.server);
    CHECK(result->reason == EndReason::ServerClosed);
    CHECK(difference(result->viewer.picture, expected) == 0);
}

TEST_CASE("An RDP client shows only complete frames") {
    Pipeline pipeline;
    pipeline.graphics.send(Command::ShowSurface, {1, 0, 30, 0, 20, 0}).start();
    pipeline.graphics.send(Command::Fill, {1, 0x1234, 0, 1, 0, 0, 100, 70}).end();
    pipeline.graphics.start().send(Command::Fill, {1, 0, 0, 1, 0, 0, 100, 70});
    const auto result = play(pipeline.server);
    CHECK(result->reason == EndReason::ServerClosed);
    Framebuffer expected;
    expected.resize(kSize);
    expected.fill({30, 20, 70, 50}, 0x1234);
    CHECK(difference(result->viewer.picture, expected) == 0);
    CHECK(result->viewer.areas.size() == 1);
}

TEST_CASE("An RDP client gets a new size from the graphics pipeline") {
    Pipeline pipeline;
    const Framebuffer picture = blockScreen({60, 90}, 5, 1);
    GraphicsServer again(pipeline.server, {60, 90});
    CHECK(play(pipeline.server)->reason == EndReason::ProtocolError);  // The surface 1 exists.
    Pipeline second;
    second.graphics.send(Command::DeleteSurface, {1});
    second.graphics.send(Command::ResetScreen, {60, 0, 90, 0});
    second.graphics.send(Command::CreateSurface, {1, 60, 90}, Bytes{0x20});
    second.graphics.send(Command::ShowSurface, {1, 0, 0, 0, 0, 0});
    second.graphics.draw(picture, GraphicsEncoding::Clear);
    const auto result = play(second.server);
    CHECK(result->reason == EndReason::ServerClosed);
    CHECK(difference(result->viewer.picture, picture) == 0);
}

TEST_CASE("ClearCodec uses small pictures again") {
    constexpr Size kSmall{20, 16};
    const Framebuffer picture = textScreen(kSmall);
    ClearEncoder encoder;
    Pipeline pipeline;
    pipeline.graphics.start().drawData(1, 8, {0, 0, 20, 16},
                                       encoder.encode(picture, ClearMethod::Runs, 3999));
    pipeline.graphics.drawData(1, 8, {50, 40, 20, 16}, encoder.useGlyph(3999)).end();
    Framebuffer expected;
    expected.resize(kSize);
    for (const Point corner : {Point{0, 0}, Point{50, 40}}) {
        for (int y = 0; y < kSmall.height; ++y) {
            std::copy_n(picture.row(y), kSmall.width, expected.row(corner.y + y) + corner.x);
        }
    }
    CHECK(difference(play(pipeline.server)->viewer.picture, expected) == 0);
    // A different size, a number that is too large, and a number without a picture.
    for (const auto& [glyph, width] : {std::pair{3999, 19}, {4000, 20}, {5, 20}}) {
        Pipeline fresh;
        ClearEncoder numbers;
        fresh.graphics.drawData(1, 8, {0, 0, 20, 16}, numbers.encode(picture, ClearMethod::Runs, 3999));
        fresh.graphics.drawData(1, 8, {0, 0, width, 16}, numbers.useGlyph(glyph));
        CHECK(fresh.reason() == EndReason::ProtocolError);
    }
}

TEST_CASE("An RDP client refuses incorrect messages of the graphics pipeline") {
    /** Send one message, and get the cause of the end. */
    const auto reasonOf = [](Command command, std::initializer_list<int> values) {
        Pipeline pipeline;
        pipeline.graphics.send(command, values);
        return pipeline.reason();
    };
    CHECK(reasonOf(Command::Fill, {2, 0, 0, 0}) == EndReason::ProtocolError);
    CHECK(reasonOf(Command::Fill, {1, 0, 0, 1, 0, 0, 101, 70}) == EndReason::ProtocolError);
    CHECK(reasonOf(Command::Fill, {1, 0, 0, 1, 5, 0, 4, 70}) == EndReason::ProtocolError);
    CHECK(reasonOf(Command::Restore, {1, 1, 0}) == EndReason::ProtocolError);
    CHECK(reasonOf(Command::ShowSurface, {1, 0, 0, 1, 0, 0}) == EndReason::ProtocolError);
    CHECK(reasonOf(Command::CreateSurface, {2, 300, 300}) == EndReason::LimitExceeded);
    CHECK(reasonOf(Command::ResetScreen, {300, 0, 300, 0}) == EndReason::LimitExceeded);
    CHECK(reasonOf(Command::ResetScreen, {0, 0, 300, 0}) == EndReason::LimitExceeded);

    Pipeline encoding;
    encoding.graphics.drawData(1, 11, {0, 0, 1, 1}, {});
    CHECK(encoding.reason() == EndReason::ProtocolError);

    Pipeline upgrade;  // The first quality of the tiles is missing.
    ProgressiveEncoder encoder(BandLayout::Extended);
    encoder.start(photoScreen(kSize), 2);
    upgrade.graphics.drawProgressive(1, encoder.upgrade(0));
    CHECK(upgrade.reason() == EndReason::ProtocolError);

    Pipeline many;  // All of the surfaces together have a limit.
    for (int i = 2; i < 7; ++i) many.graphics.send(Command::CreateSurface, {i, 200, 200});
    CHECK(many.reason() == EndReason::LimitExceeded);
}
