// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "sign_in_attempts.h"

#include <algorithm>
#include <span>
#include <stdexcept>

#include "security.h"
#include "solid_sign_in.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"

namespace solidvnc::rfb {
namespace {

/**
 * Compare two values. The time does not depend on their contents.
 * @param a  The first value.
 * @param b  The second value.
 */
bool sameSecret(std::span<const std::uint8_t> a, std::span<const std::uint8_t> b) {
    if (a.size() != b.size()) return false;
    volatile std::uint8_t different = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        different = static_cast<std::uint8_t>(different | (a[i] ^ b[i]));
    }
    return different == 0;
}

/**
 * Get the bytes of a text.
 * @param text  The text.
 */
std::span<const std::uint8_t> bytesOf(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

}  // namespace

Attempt::~Attempt() { wipe(password_); }

bool Attempt::matches(std::string_view known) const {
    return method_ == SignInMethod::UserName && sameSecret(bytesOf(password_), bytesOf(known));
}

UserNameAttempt::UserNameAttempt(ByteReader& reader, const SecurityInfo& security)
    : Attempt(SignInMethod::UserName, security) {
    const std::uint32_t userLength = reader.u32();
    const std::uint32_t passwordLength = reader.u32();
    userName_ = reader.string(userLength, kMaxCredential, "the user name");
    password_ = reader.string(passwordLength, kMaxCredential, "the password");
}

VncPasswordAttempt::VncPasswordAttempt(Connection& connection, const SecurityInfo& security)
    : Attempt(SignInMethod::VncPassword, security) {
    tls::randomBytes(challenge_);
    connection.send(ByteWriter().bytes(challenge_));
    connection.reader().read(answer_);
}

bool VncPasswordAttempt::matches(std::string_view known) const {
    std::array<std::uint8_t, 16> expected = challenge_;
    answerVncChallenge(known, expected);
    return sameSecret(expected, answer_);
}

// --- SolidAttempt ---

SolidAttempt::SolidAttempt(Connection& connection, const SecurityInfo& security,
                           const tls::Credentials& credentials, const ServerOptions& options, Wait wait)
    : Attempt(SignInMethod::UserName, security), connection_(connection), credentials_(credentials),
      wait_(std::move(wait)) {
    tls::randomBytes(random_);
    ByteWriter offer;
    offer.bytes(random_);
    offer.u8(static_cast<std::uint8_t>(options.tokens.size() + (options.acceptUserName ? 1 : 0)));
    for (const TokenMethod& method : options.tokens) {
        ByteWriter values;
        if (method.type == TokenType::OpenIdConnect) {
            putText(values, method.issuer);
            putText(values, method.clientId);
            putText(values, method.scope);
            putText(values, method.clientSecret);
        }
        offer.u8(static_cast<std::uint8_t>(method.type));
        offer.u16(static_cast<std::uint16_t>(values.data().size())).bytes(values.data());
    }
    if (options.acceptUserName) offer.u8(kPasswordMethod).u16(0);
    connection.send(offer);

    ByteReader& reader = connection.reader();
    const std::uint8_t number = reader.u8();
    if (number == kPasswordMethod && options.acceptUserName) {
        userName_ = readText(reader, kMaxCredential, "the user name");
        password_ = readText(reader, kMaxCredential, "the password");
        return;
    }
    const auto type = static_cast<TokenType>(number);
    const auto hasType = [&](const TokenMethod& method) { return method.type == type; };
    if (std::ranges::none_of(options.tokens, hasType)) {
        throw ProtocolError("The client selected a sign-in method that the server did not offer.");
    }
    method_ = type == TokenType::Kerberos ? SignInMethod::Kerberos : SignInMethod::OpenIdConnect;
    token_ = readToken(reader);
}

SignInBinding SolidAttempt::binding() const {
    return tls::signInBinding(credentials_.identity().fingerprint, random_);
}

std::vector<std::uint8_t> SolidAttempt::continueToken(std::span<const std::uint8_t> answer) const {
    if (method_ == SignInMethod::UserName) return Attempt::continueToken(answer);
    ByteWriter message;
    putToken(message.u8(static_cast<std::uint8_t>(SignInStep::Token)), answer);
    connection_.send(message);
    std::vector<std::uint8_t> next;
    wait_([&] { next = readToken(connection_.reader()); });
    return next;
}

std::optional<std::vector<std::string>> SolidAttempt::ask(const SignInQuestions& questions) const {
    const auto tooLong = [](const SignInQuestion& question) { return question.text.size() > kMaxQuestionText; };
    if (questions.text.size() > kMaxQuestionText || questions.questions.size() > kMaxQuestions ||
        std::ranges::any_of(questions.questions, tooLong)) {
        throw std::invalid_argument("The questions of the sign-in are too long.");
    }
    ByteWriter message;
    message.u8(static_cast<std::uint8_t>(SignInStep::Questions));
    putText(message, questions.text);
    message.u8(static_cast<std::uint8_t>(questions.questions.size()));
    for (const SignInQuestion& question : questions.questions) {
        putText(message.u8(question.secret ? 1 : 0), question.text);
    }
    connection_.send(message);
    std::vector<std::string> answers(questions.questions.size());
    wait_([&] {
        for (std::string& answer : answers) answer = readText(connection_.reader(), kMaxAnswer, "the answer");
    });
    return answers;
}

}  // namespace solidvnc::rfb
