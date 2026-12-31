// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <functional>
#include <stdexcept>
#include <vector>

#include "solidvnc/base/session.h"

using namespace solidvnc;

namespace {

/** A session without a network. The test supplies the functions. */
class FakeSession final : public Session {
public:
    using Session::Session;

    std::function<void()> onOpen = [] {};
    std::function<void()> onStep = [this] { stop(); };
    Feature available = Feature::None;
    int sent = 0;
    int interrupts = 0;

    Feature features() const noexcept override { return available; }

protected:
    void open() override { onOpen(); }
    void step() override { onStep(); }
    void interrupt() noexcept override { ++interrupts; }
    void doSendKey(std::uint32_t, bool) override { ++sent; }
    void doSendPointer(Point, std::uint8_t) override { throw NetworkError("broken"); }
    void doSendClipboard(std::string_view) override { ++sent; }
    void doRequestDesktopSize(Size) override { ++sent; }
};

/** Keeps the states. */
class StateLog final : public SessionListener {
public:
    void onStateChanged(SessionState state) override { states.push_back(state); }
    std::vector<SessionState> states;
};

}  // namespace

TEST_CASE("A session goes through its states and stops") {
    StateLog log;
    FakeSession session(log);
    CHECK(session.run().reason == EndReason::Stopped);
    CHECK(log.states == std::vector{SessionState::Connecting, SessionState::Connected,
                                    SessionState::Ended});
    CHECK(session.interrupts > 0);
}

TEST_CASE("A session that stops before run() does not open") {
    StateLog log;
    FakeSession session(log);
    session.onOpen = [] { FAIL("open() must not occur"); };
    session.stop();
    CHECK(session.run().reason == EndReason::Stopped);
}

TEST_CASE("An exception becomes the end reason") {
    StateLog log;
    FakeSession session(log);
    SUBCASE("SolidVNC error") {
        session.onOpen = [] { throw AuthenticationError("no"); };
        const SessionResult result = session.run();
        CHECK(result.reason == EndReason::AuthenticationFailed);
        CHECK(result.message == "no");
    }
    SUBCASE("Not sufficient memory") {
        session.onStep = [] { throw std::bad_alloc(); };
        CHECK(session.run().reason == EndReason::LimitExceeded);
    }
    SUBCASE("Other error") {
        session.onStep = [] { throw std::runtime_error("other"); };
        CHECK(session.run().reason == EndReason::InternalError);
    }
    SUBCASE("Error after stop()") {
        session.onStep = [&] {
            session.stop();
            throw NetworkError("closed");
        };
        CHECK(session.run().reason == EndReason::Stopped);
    }
}

TEST_CASE("Input goes to the server only when it is permitted") {
    StateLog log;
    FakeSession session(log);
    CHECK_FALSE(session.sendKey('a', true));  // There is no connection.
    session.onStep = [&] {
        CHECK(session.sendKey('a', true));
        CHECK_FALSE(session.sendPointer({1, 1}, 0));  // The network is broken.
        CHECK_FALSE(session.sendClipboard("text"));   // The feature is not there.
        CHECK_FALSE(session.requestDesktopSize({10, 10}));
        session.available = Feature::Clipboard | Feature::DesktopResize;
        CHECK(session.sendClipboard("text"));
        CHECK_FALSE(session.requestDesktopSize({0, 10}));
        CHECK(session.requestDesktopSize({10, 10}));
        session.setViewOnly(true);
        CHECK_FALSE(session.sendKey('a', false));
        CHECK_FALSE(session.sendClipboard("text"));
        session.stop();
    };
    session.run();
    CHECK(session.sent == 3);
    CHECK_FALSE(session.sendKey('a', false));
}
