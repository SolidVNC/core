// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The sign-in between two SolidVNC computers.
#include <doctest/doctest.h>

#include <functional>
#include <future>
#include <stdexcept>
#include <thread>

#include "pipe.h"
#include "solidvnc/base/error.h"
#include "solidvnc/rfb/client_session.h"
#include "solidvnc/rfb/server_session.h"

using namespace solidvnc;
using namespace solidvnc::test;
using namespace std::chrono_literals;

namespace {

using Bytes = std::vector<std::uint8_t>;
using Answers = std::optional<std::vector<std::string>>;

const TokenMethod kKerberos{TokenType::Kerberos, {}, {}, {}};
const TokenMethod kWebSignIn{TokenType::OpenIdConnect, "https://id.example.com/realm", "solidvnc", "openid", "not-secret"};

/** A server whose decision is a function of the test. */
class Server final : public rfb::ServerListener {
public:
    rfb::Decision onSignIn(const rfb::SignInAttempt& attempt) override { return decide(attempt); }
    void onConnected(bool) override { connected = true; }

    std::function<rfb::Decision(const rfb::SignInAttempt&)> decide;
    std::atomic<bool> connected{false};
};

/** A viewer whose answers are functions of the test. */
class Viewer final : public SessionListener {
public:
    bool onIdentity(const ServerIdentity&) override { return true; }
    std::optional<Credentials> onCredentials(const CredentialRequest& value) override {
        request = value;
        return signIn();
    }
    Answers onQuestions(const SignInQuestions& value) override {
        questions.push_back(value);
        return answer ? answer(value) : std::nullopt;
    }
    void onUpdate(const Framebuffer&, const std::vector<Rect>&) override {
        if (session) session->stop();
    }

    std::function<std::optional<Credentials>()> signIn = [] { return Credentials{"sam", "secret", nullptr}; };
    std::function<Answers(const SignInQuestions&)> answer;
    CredentialRequest request;
    std::vector<SignInQuestions> questions;
    Session* session = nullptr;
};

/** Two rounds of tokens, such as Kerberos can have. */
class TwoTokens final : public TokenExchange {
public:
    TokenType type() const noexcept override { return TokenType::Kerberos; }
    Bytes next(std::span<const std::uint8_t> answer) override {
        if (answer.empty()) return Bytes(kMaxToken, 7);
        return answer[0] == 8 ? Bytes{9} : Bytes{};
    }
};

/** The ends of the two sessions. */
struct Ends {
    SessionResult server;
    SessionResult viewer;
};

/**
 * Connect a viewer with a server until the first picture or an error.
 * @param server   Receives the events of the server.
 * @param viewer   Receives the events of the viewer.
 * @param options  The settings of the server.
 */
Ends connect(Server& server, Viewer& viewer, rfb::ServerOptions options = {}) {
    static const tls::Credentials credentials = tls::Credentials::generate("test-server");
    rfb::ServerScreen screen({16, 16}, "test");
    auto [clientEnd, serverEnd] = makePipe();
    rfb::ServerSession serverSession(std::move(serverEnd), screen, credentials, server, std::move(options));
    rfb::ClientSession clientSession(std::move(clientEnd), viewer);
    viewer.session = &clientSession;
    auto result = std::async(std::launch::async, [&] { return serverSession.run(); });
    const SessionResult viewerResult = clientSession.run();
    return {result.get(), viewerResult};
}

}  // namespace

TEST_CASE("The nonce text is base64url") {
    SignInBinding binding{};
    for (std::size_t i = 0; i < binding.size(); ++i) binding[i] = static_cast<std::uint8_t>(0xFF - i * 5);
    // Python: base64.urlsafe_b64encode(bytes(255 - i * 5 for i in range(32))).rstrip(b"=")
    CHECK(nonceText(binding) == "__r18Ovm4dzX0s3Iw765tK-qpaCblpGMh4J9eHNuaWQ");
}

TEST_CASE("A SolidVNC server asks more questions after the password") {
    Server server;
    Viewer viewer;
    std::vector<std::string> codes;
    server.decide = [&](const rfb::SignInAttempt& attempt) {
        CHECK(attempt.method() == rfb::SignInMethod::UserName);
        CHECK(attempt.userName() == "sam");
        CHECK(attempt.token().empty());
        if (!attempt.matches("secret")) return rfb::Decision::refuse("The password is not correct.");
        for (int round = 0; round < 3; ++round) {
            const Answers answers = attempt.ask({"Two-factor", {{"Code", true}, {"Name of this device", false}}});
            REQUIRE(answers);
            REQUIRE(answers->size() == 2);
            codes.push_back(answers->front());
            if (codes.back() == "123456") return rfb::Decision::accept();
        }
        return rfb::Decision::refuse("The code is not correct.");
    };
    SUBCASE("The second code is correct") {
        viewer.answer = [&](const SignInQuestions&) {
            return Answers{{viewer.questions.size() == 2 ? "123456" : "000000", "laptop"}};
        };
        const Ends ends = connect(server, viewer);
        CHECK(server.connected);
        CHECK(codes == std::vector<std::string>{"000000", "123456"});
        REQUIRE(viewer.questions.size() == 2);
        CHECK(viewer.questions[0] ==
              SignInQuestions{"Two-factor", {{"Code", true}, {"Name of this device", false}}});
        CHECK(ends.viewer.reason == EndReason::Stopped);
    }
    SUBCASE("No code is correct") {
        viewer.answer = [](const SignInQuestions&) { return Answers{{"1", "2", "3"}}; };
        const Ends ends = connect(server, viewer);
        CHECK(codes.size() == 3);
        CHECK(ends.viewer.reason == EndReason::AuthenticationFailed);
        CHECK(ends.viewer.message == "The code is not correct.");
        CHECK_FALSE(server.connected);
    }
    SUBCASE("The user gives no answer") {
        const Ends ends = connect(server, viewer);
        CHECK(ends.viewer.reason == EndReason::Cancelled);
        CHECK(ends.server.reason == EndReason::ServerClosed);
        CHECK_FALSE(server.connected);
    }
    SUBCASE("The password is not correct") {
        viewer.signIn = [] { return Credentials{"sam", "secret?", nullptr}; };
        CHECK(connect(server, viewer).viewer.message == "The password is not correct.");
        CHECK(viewer.questions.empty());
    }
}

TEST_CASE("A token replaces the password") {
    Server server;
    Viewer viewer;
    rfb::ServerOptions options;
    options.tokens = {kKerberos, kWebSignIn};
    Bytes token;
    SignInBinding binding{};
    SUBCASE("OpenID Connect") {
        viewer.signIn = [] {
            return Credentials{{}, {}, std::make_shared<SingleToken>(TokenType::OpenIdConnect, Bytes{1, 2, 3})};
        };
        server.decide = [&](const rfb::SignInAttempt& attempt) {
            CHECK(attempt.method() == rfb::SignInMethod::OpenIdConnect);
            CHECK_FALSE(attempt.matches(""));
            token.assign(attempt.token().begin(), attempt.token().end());
            binding = attempt.binding();
            return rfb::Decision::accept();
        };
        SUBCASE("With a password as the alternative") {}
        SUBCASE("Without a password") { options.acceptUserName = false; }
        connect(server, viewer, options);
        CHECK(server.connected);
        CHECK(token == Bytes{1, 2, 3});
        CHECK(viewer.request.tokens == options.tokens);
        CHECK(viewer.request.acceptsPassword == options.acceptUserName);
        CHECK(viewer.request.binding == binding);
        // Each connection has a different value.
        const SignInBinding before = binding;
        connect(server, viewer, options);
        CHECK(binding != before);
        CHECK(viewer.request.binding == binding);
    }
    SUBCASE("Kerberos with two rounds") {
        viewer.signIn = [] { return Credentials{{}, {}, std::make_shared<TwoTokens>()}; };
        server.decide = [&](const rfb::SignInAttempt& attempt) {
            CHECK(attempt.method() == rfb::SignInMethod::Kerberos);
            CHECK(attempt.token().size() == kMaxToken);
            CHECK(attempt.continueToken(Bytes{8}) == Bytes{9});
            CHECK(attempt.continueToken(Bytes{5}).empty());
            return rfb::Decision::accept();
        };
        connect(server, viewer, options);
        CHECK(server.connected);
    }
    SUBCASE("A method that the server did not offer") {
        options.tokens = {kKerberos};
        viewer.signIn = [] {
            return Credentials{{}, {}, std::make_shared<SingleToken>(TokenType::OpenIdConnect, Bytes{1})};
        };
        server.decide = [](const rfb::SignInAttempt&) { return rfb::Decision::accept(); };
        CHECK(connect(server, viewer, options).server.reason == EndReason::ProtocolError);
        CHECK_FALSE(server.connected);
    }
}

TEST_CASE("The time limit of a sign-in step is for the person at the client") {
    Server server;
    Viewer viewer;
    server.decide = [](const rfb::SignInAttempt& attempt) {
        return attempt.ask({"", {{"Code", true}}}) ? rfb::Decision::accept() : rfb::Decision::refuse("");
    };
    rfb::ServerOptions options;
#ifdef SOLIDVNC_CLASSIC_MAC
    // The encryption alone can need some seconds in the simulator.
    options.handshakeTimeout = 8s;
#else
    options.handshakeTimeout = 1000ms;
#endif
    viewer.answer = [&](const SignInQuestions&) {
        std::this_thread::sleep_for(options.handshakeTimeout + 500ms);
        return Answers{{"1"}};
    };
    SUBCASE("The person is sufficiently quick") {
        connect(server, viewer, options);
        CHECK(server.connected);
    }
    SUBCASE("The person is too slow") {
        options.answerTimeout = 500ms;
        CHECK(connect(server, viewer, options).server.reason == EndReason::TimedOut);
        CHECK_FALSE(server.connected);
    }
}

TEST_CASE("A server refuses single sign-on methods that are not correct") {
    Server server;
    Viewer viewer;
    rfb::ServerOptions options;
    options.tokens = {kWebSignIn};
    SUBCASE("No encryption") { options.tokens[0].issuer = "http://id.example.com"; }
    SUBCASE("A space in the address") { options.tokens[0].issuer = "https://id.example.com/ -x"; }
    SUBCASE("A long value") { options.tokens[0].scope = std::string(2000, 'x'); }
    SUBCASE("An unknown type") { options.tokens[0].type = static_cast<TokenType>(1); }
    CHECK_THROWS_AS(connect(server, viewer, options), std::invalid_argument);
}
