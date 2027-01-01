// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for the two sides of the sign-in between SolidVNC computers. In
// a session, this data is in the encryption, thus the other tests cannot get to it.
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "connection.h"
#include "messages.h"
#include "sign_in_attempts.h"
#include "solid_sign_in.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/recording.h"

using namespace solidvnc;

namespace {

/** Gives an answer to all questions, and examines the values. */
class Viewer final : public SessionListener {
public:
    std::optional<Credentials> onCredentials(const CredentialRequest& request) override {
        for (const TokenMethod& method : request.tokens) {
            if (!rfb::isCorrect(method)) __builtin_trap();
        }
        if (request.tokens.empty()) return Credentials{"sam", "secret"};
        return Credentials{{}, {}, std::make_shared<SingleToken>(request.tokens[0].type, std::vector<std::uint8_t>(3))};
    }
    std::optional<std::vector<std::string>> onQuestions(const SignInQuestions& request) override {
        if (request.questions.size() > kMaxQuestions) __builtin_trap();
        return std::vector<std::string>{"123456"};
    }
};

/**
 * Operate the side of the server.
 * @param connection  The data of the client.
 */
void serve(rfb::Connection& connection) {
    static const tls::Credentials credentials = tls::Credentials::generate("fuzz");
    rfb::ServerOptions options;
    options.tokens = {{TokenType::Kerberos, {}, {}, {}}, {TokenType::OpenIdConnect, "https://id", "id", "openid"}};
    const SecurityInfo security;
    const rfb::SolidAttempt attempt(connection, security, credentials, options, [](const auto& action) { action(); });
    static_cast<void>(attempt.matches("secret"));
    if (!attempt.token().empty()) static_cast<void>(attempt.continueToken(attempt.token()));
    const auto answers = attempt.ask({"Text", {{"Code", true}, {"Name", false}}});
    if (!answers || answers->size() != 2) __builtin_trap();
}

}  // namespace

/**
 * Do one test.
 * @param data  The side (1 byte), and the data of the other side.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) return 0;
    rfb::Connection connection(std::make_unique<ReplayStream>(std::vector<std::uint8_t>(data + 1, data + size)));
    try {
        if (data[0] % 2 == 0) {
            serve(connection);
        } else {
            Viewer viewer;
            const rfb::ClientOptions options;
            rfb::SignIn session{connection, viewer, options, {}, "AB:CD"};
            rfb::makeSolidSignIn(rfb::kX509Solid)->signIn(session);
        }
    } catch (const Error&) {
        // The data is not correct. This is the usual result.
    }
    return 0;
}
