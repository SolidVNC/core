// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <thread>

#include "solidvnc/base/tcp_listener.h"
#include "solidvnc/rdp/client_session.h"

using namespace solidvnc;

TEST_CASE("An RDP session reports a server that does not answer the port") {
    std::uint16_t port = 0;
    {
        TcpListener closed({"127.0.0.1", 0});
        port = closed.port();
    }
    SessionListener listener;
    rdp::ClientSession session({"127.0.0.1", port}, listener);
    const SessionResult result = session.run();
    CHECK(result.reason == EndReason::NetworkError);
    CHECK(session.state() == SessionState::Ended);
    CHECK_FALSE(session.sendKey('a', true));
}

TEST_CASE("stop() ends an RDP session that waits for the server") {
    TcpListener silent({"127.0.0.1", 0});
    SessionListener listener;
    rdp::ClientSession session({"127.0.0.1", silent.port()}, listener);
    SessionResult result{EndReason::InternalError, {}};
    std::thread thread([&] { result = session.run(); });
    const std::unique_ptr<TcpStream> server = silent.accept();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto start = std::chrono::steady_clock::now();
    session.stop();
    thread.join();
    CHECK(result.reason == EndReason::Stopped);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
}

TEST_CASE("stop() before run() ends an RDP session") {
    SessionListener listener;
    rdp::ClientSession session({"127.0.0.1", 1}, listener);
    session.stop();
    CHECK(session.run().reason == EndReason::Stopped);
}
