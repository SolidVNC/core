// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <condition_variable>
#include <future>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

#include "gateway_messages.h"
#include "gateway.h"
#include "solidvnc/base/error.h"
#include "solidvnc/p2p/gateway.h"

using namespace solidvnc;
using namespace solidvnc::p2p;
using namespace std::chrono_literals;

namespace {

using Bytes = std::vector<std::uint8_t>;

/** A source that gives a text in small parts. */
class TextSource final : public InputStream {
public:
    /**
     * Make a source.
     * @param text  The text.
     */
    explicit TextSource(std::string text) : text_(std::move(text)) {}

    std::size_t readSome(std::span<std::uint8_t> out) override {
        const std::size_t size = std::min<std::size_t>({out.size(), text_.size() - at_, 7});
        std::copy_n(text_.begin() + static_cast<std::ptrdiff_t>(at_), size, out.begin());
        at_ += size;
        return size;
    }

private:
    std::string text_;
    std::size_t at_ = 0;
};

/** Keeps the last state of a host. */
class Watcher {
public:
    /** Get the function for GatewayHost. */
    std::function<void(const GatewayState&)> listener() {
        return [this](const GatewayState& state) {
            const std::scoped_lock lock(mutex_);
            state_ = state;
            changed_.notify_all();
        };
    }

    /**
     * Wait for a state.
     * @param test  Tells if the state is the correct one.
     * @return The state. It is not the correct one if the time ended.
     */
    template <class Test>
    GatewayState wait(Test test) {
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, 20s, [&] { return test(state_); });
        return state_;
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    GatewayState state_;
};

/** A gateway and a host that waits at it. */
struct WaitingHost {
    test::Gateway gateway;
    Watcher watcher;
    GatewayHost host{gateway.options(), createGatewaySecret(), watcher.listener()};

    WaitingHost() { REQUIRE(watcher.wait([](const GatewayState& state) { return state.connected; }).connected); }
};

/**
 * Send a byte from the client to the host and back.
 * @param client  The client side.
 * @param host    The host side.
 */
void checkPair(Stream& client, Stream& host) {
    Bytes byte{42};
    client.write(byte);
    byte[0] = 0;
    REQUIRE(host.readSome(byte) == 1);
    CHECK(byte[0] == 42);
    host.write(Bytes{43});
    REQUIRE(client.readSome(byte) == 1);
    CHECK(byte[0] == 43);
}

}  // namespace

TEST_CASE("A code can have spaces, hyphens and capital letters") {
    CHECK(parseGatewayCode("123 456-789") == "123456789");
    CHECK(parseGatewayCode("ABCD-efgh-2345-67ab") == "abcdefgh234567ab");
    CHECK(formatGatewayCode("123456789") == "123-456-789");
    CHECK(formatGatewayCode("abcdefgh234567ab") == "abcd-efgh-2345-67ab");
    for (const char* text : {"", "12345678", "1234567890", "12345678a", "abcdefgh234567a1", "abcdefgh234567ab\n"}) {
        CHECK_THROWS_AS(static_cast<void>(parseGatewayCode(text)), std::invalid_argument);
    }
    CHECK(createGatewaySecret().size() == 43);
    CHECK(createGatewaySecret() != createGatewaySecret());
}

TEST_CASE("The reader divides the messages and refuses incorrect ones") {
    TextSource source("HELLO 1 -\nPING\nEND");
    GatewayReader reader(source);
    CHECK(reader.next() == GatewayMessage{"HELLO", "1", "-"});
    CHECK(reader.next() == GatewayMessage{"PING"});
    CHECK_FALSE(reader.next().has_value());
    for (const std::string& text : {std::string("\n"), std::string("A  B\n"), std::string("A \n"), std::string("A\r\n"),
                                    std::string("\xC3\xA4\n"), std::string(9000, 'A')}) {
        TextSource incorrect(text);
        GatewayReader other(incorrect);
        CHECK_THROWS_AS(other.next(), ProtocolError);
    }
}

TEST_CASE("The servers of the gateway go to the settings") {
    DirectOptions options;
    addServers({"SERVERS", "STUN,stun.example,3478", "STUN,-,5990", "NEW,1,2,3", "TURN,::1,3479,dXNlcg,cGFzcw",
                "TURNTCP,-,3478,dXNlcg,cGFzcw", "TURNTLS,-,5349,dXNlcg,cGFzcw"}, "gateway", options);
    REQUIRE(options.stunServers.size() == 2);
    CHECK(options.stunServers[0] == Endpoint{"stun.example", 3478});
    CHECK(options.stunServers[1] == Endpoint{"gateway", 5990});
    REQUIRE(options.turnServers.size() == 3);
    CHECK((options.turnServers[0].transport == TurnTransport::Udp));
    CHECK((options.turnServers[1].transport == TurnTransport::Tcp));
    CHECK((options.turnServers[2].transport == TurnTransport::Tls));
    CHECK(options.turnServers[2].address == Endpoint{"gateway", 5349});
    CHECK(options.turnServers[0].address == Endpoint{"::1", 3479});
    CHECK(options.turnServers[0].userName == "user");
    CHECK(options.turnServers[0].password == "pass");
    for (const char* word : {"STUN,a,0", "STUN,a,70000", "STUN,a,1x", "STUN,,1", "TURN,a,1,*,cGFzcw"}) {
        CHECK_THROWS_AS(addServers({"SERVERS", word}, "gateway", options), ProtocolError);
    }
    CHECK_THROWS_AS(addServers(GatewayMessage(18, "STUN,a,1"), "gateway", options), ProtocolError);
}

TEST_CASE("A client connects with the permanent code, more than one time") {
    WaitingHost waiting;
    const std::string code = waiting.watcher.wait([](const GatewayState&) { return true; }).permanentCode;
    CHECK(code == test::Gateway::kPermanentCode);
    for (int i = 0; i < 2; ++i) {
        GatewayClient client(waiting.gateway.options());
        const auto connection = client.connect(formatGatewayCode(code));
        const GatewayVisitor visitor = waiting.host.accept();
        REQUIRE(visitor.connection);
        CHECK_FALSE(visitor.byOneTimeCode);
        checkPair(*connection, *visitor.connection);
    }
}

TEST_CASE("A one-time code is good for one client") {
    WaitingHost waiting;
    waiting.host.useOneTimeCode(true);
    const std::string code =
        waiting.watcher.wait([](const GatewayState& state) { return !state.oneTimeCode.empty(); }).oneTimeCode;
    REQUIRE(code == "123456789");
    const auto connection = GatewayClient(waiting.gateway.options()).connect(code);
    const GatewayVisitor visitor = waiting.host.accept();
    REQUIRE(visitor.connection);
    CHECK(visitor.byOneTimeCode);
    checkPair(*connection, *visitor.connection);
    const auto state = waiting.watcher.wait([](const GatewayState& item) { return item.oneTimeCode.empty(); });
    CHECK(state.oneTimeCode.empty());
    CHECK(state.connected);
    GatewayClient second(waiting.gateway.options());
    CHECK_THROWS_AS(second.connect(code), RefusedError);
}

TEST_CASE("The host connects again after a failure, and gets a new one-time code") {
    WaitingHost waiting;
    waiting.host.useOneTimeCode(true);
    waiting.watcher.wait([](const GatewayState& state) { return !state.oneTimeCode.empty(); });
    waiting.gateway.disconnect();
    const auto lost = waiting.watcher.wait([](const GatewayState& state) { return !state.connected; });
    CHECK_FALSE(lost.connected);
    CHECK_FALSE(lost.problem.empty());
    CHECK(lost.oneTimeCode.empty());
    const auto again = waiting.watcher.wait([](const GatewayState& state) { return !state.oneTimeCode.empty(); });
    CHECK(again.oneTimeCode == "123456790");
    CHECK(again.problem.empty());
}

TEST_CASE("The client reports the problems of the gateway") {
    test::Gateway gateway;
    GatewayOptions options = gateway.options();
    SUBCASE("a code that no computer has") {
        CHECK_THROWS_AS(GatewayClient(options).connect("111 222 333"), RefusedError);
    }
    SUBCASE("a text that is not a code") {
        CHECK_THROWS_AS(GatewayClient(options).connect("hello"), std::invalid_argument);
    }
    SUBCASE("an incorrect access key") {
        options.accessKey = "incorrect";
        CHECK_THROWS_AS(GatewayClient(options).connect("111222333"), AuthenticationError);
    }
    SUBCASE("an unknown identity") {
        options.trust = [](const ServerIdentity&) { return false; };
        CHECK_THROWS_AS(GatewayClient(options).connect("111222333"), EncryptionError);
        options.trust = nullptr;
        CHECK_THROWS_AS(GatewayClient(options).connect("111222333"), EncryptionError);
    }
    SUBCASE("no answer") {
        gateway.silent = true;
        options.timeout = 1s;
        CHECK_THROWS_AS(GatewayClient(options).connect("111222333"), TimeoutError);
    }
    SUBCASE("a gateway that does not encrypt") {
        TcpListener listener({"127.0.0.1", 0});
        options.gateway.port = listener.port();
        options.timeout = 300ms;
        CHECK_THROWS_AS(GatewayClient(options).connect("111222333"), TimeoutError);
    }
}

TEST_CASE("The host finds a gateway that stopped without a message") {
    test::Gateway gateway;
    gateway.silent = true;
    GatewayOptions options = gateway.options();
    options.keepAlive = 100ms;
    Watcher watcher;
    const GatewayHost host(options, {}, watcher.listener());
    watcher.wait([](const GatewayState& state) { return state.connected; });
    const auto state = watcher.wait([](const GatewayState& item) { return !item.problem.empty(); });
    CHECK(state.problem == "The gateway did not answer in time.");
}

TEST_CASE("The signs of life keep the connection open") {
    test::Gateway gateway;
    GatewayOptions options = gateway.options();
    options.keepAlive = 200ms;
    Watcher watcher;
    const GatewayHost host(options, {}, watcher.listener());
    watcher.wait([](const GatewayState& state) { return state.connected; });
    std::this_thread::sleep_for(1500ms);
    CHECK(watcher.wait([](const GatewayState&) { return true; }).connected);
}

TEST_CASE("stop() and shutdown() end each wait") {
    SUBCASE("accept()") {
        WaitingHost waiting;
        auto accepted = std::async(std::launch::async, [&] { return waiting.host.accept(); });
        CHECK(accepted.wait_for(50ms) == std::future_status::timeout);
        waiting.host.stop();
        CHECK((accepted.get().connection == nullptr));
    }
    SUBCASE("connect()") {
        // The listener accepts no connection, thus the encryption cannot start.
        TcpListener listener({"127.0.0.1", 0});
        GatewayOptions options;
        options.gateway = {"127.0.0.1", listener.port()};
        GatewayClient client(options);
        std::thread stopper([&] {
            std::this_thread::sleep_for(100ms);
            client.shutdown();
        });
        CHECK_THROWS_AS(client.connect("111222333"), CancelledError);
        stopper.join();
    }
    SUBCASE("connect() after shutdown()") {
        GatewayClient client(GatewayOptions{});
        client.shutdown();
        CHECK_THROWS_AS(client.connect("111222333"), CancelledError);
    }
}
