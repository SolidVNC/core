// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solid_sign_in.h"

#include <algorithm>
#include <array>
#include <stdexcept>

#include "solidvnc/base/approval.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::rfb {
namespace {

/** The client side of the sign-in. */
class SolidSignIn final : public SecurityMethod {
public:
    using SecurityMethod::SecurityMethod;
    std::optional<SecurityInfo> info() const override { return std::nullopt; }

    void signIn(SignIn& session) override {
        Credentials credentials = askCredentials(session.listener, readMethods(session));
        ByteWriter message;
        if (credentials.token) {
            message.u8(static_cast<std::uint8_t>(credentials.token->type()));
            putToken(message, credentials.token->next({}));
        } else {
            message.u8(kPasswordMethod);
            putText(message, credentials.userName);
            putText(message, credentials.password);
        }
        wipe(credentials.password);
        session.connection.send(message);
        message.wipe();
        while (doStep(session, credentials.token.get())) {}
    }

private:
    /**
     * Read the methods that the server accepts.
     * @param session  The objects of the session.
     */
    static CredentialRequest readMethods(SignIn& session) {
        ByteReader& reader = session.connection.reader();
        CredentialRequest request{session.security, true};
        request.acceptsPassword = false;
        std::array<std::uint8_t, 32> random{};
        reader.read(random);
        request.binding = tls::signInBinding(session.fingerprint, random);
        for (int left = reader.u8(); left > 0; --left) {
            const std::uint8_t number = reader.u8();
            std::size_t length = reader.u16();
            TokenMethod method{static_cast<TokenType>(number), {}, {}, {}, {}};
            if (method.type == TokenType::OpenIdConnect) {
                for (std::string* value : {&method.issuer, &method.clientId, &method.scope, &method.clientSecret}) {
                    *value = readText(reader, kMaxCredential, "the sign-in method");
                    if (length < value->size() + 2) throw ProtocolError("A sign-in method is not correct.");
                    length -= value->size() + 2;
                }
            }
            reader.skip(length);  // A newer server can have more values.
            if (number == kPasswordMethod) request.acceptsPassword = true;
            else if (isCorrect(method)) request.tokens.push_back(std::move(method));
        }
        if (!request.acceptsPassword && request.tokens.empty()) {
            throw UnsupportedError("The server has no sign-in method that this viewer knows.");
        }
        return request;
    }

    /**
     * Do one step that the server asks for.
     * @param session  The objects of the session.
     * @param token    Makes the tokens, or null for a password.
     * @return False at the end.
     */
    static bool doStep(SignIn& session, TokenExchange* token) {
        ByteReader& reader = session.connection.reader();
        ByteWriter answer;
        switch (static_cast<SignInStep>(reader.u8())) {
            case SignInStep::End: return false;
            case SignInStep::Questions: answerQuestions(session.listener, reader, answer); break;
            case SignInStep::Token: {
                const std::vector<std::uint8_t> data = readToken(reader);
                if (token == nullptr) throw ProtocolError("The server answered a token that it did not get.");
                putToken(answer, token->next(data));
                break;
            }
            default: throw ProtocolError("The server sent a sign-in step that is not correct.");
        }
        session.connection.send(answer);
        answer.wipe();
        return true;
    }

    /**
     * Read the questions of the server, and ask the user.
     * @param listener  Asks the user.
     * @param reader    The data from the server.
     * @param message   Receives the answers.
     */
    static void answerQuestions(SessionListener& listener, ByteReader& reader, ByteWriter& message) {
        SignInQuestions request;
        request.text = readText(reader, kMaxQuestionText, "the text of the server");
        request.questions.resize(reader.u8());
        if (request.questions.size() > kMaxQuestions) throw ProtocolError("The server asked too many questions.");
        for (SignInQuestion& question : request.questions) {
            question.secret = reader.u8() != 0;
            question.text = readText(reader, kMaxQuestionText, "a question of the server");
        }
        std::optional<std::vector<std::string>> answers = listener.onQuestions(request);
        if (!answers) throw CancelledError("The user gave no answer.");
        answers->resize(request.questions.size());
        for (std::string& answer : *answers) {
            putText(message, answer);
            wipe(answer);
        }
    }
};

}  // namespace

void putText(ByteWriter& message, std::string_view text) {
    message.u16(static_cast<std::uint16_t>(text.size())).text(text);
}

void putToken(ByteWriter& message, std::span<const std::uint8_t> token) {
    if (token.size() > kMaxToken) throw std::invalid_argument("The sign-in token is too long.");
    message.u16(static_cast<std::uint16_t>(token.size())).bytes(token);
}

std::string readText(ByteReader& reader, std::uint32_t limit, const char* what) {
    return reader.string(reader.u16(), limit, what);
}

std::vector<std::uint8_t> readToken(ByteReader& reader) {
    std::vector<std::uint8_t> token(reader.u16());
    reader.read(token);
    return token;
}

bool isCorrect(const TokenMethod& method) {
    if (method.type == TokenType::Kerberos) return true;
    if (method.type != TokenType::OpenIdConnect) return false;
    // A viewer opens the address in a browser, thus it must be a web address.
    return method.issuer.starts_with("https://") && method.issuer.size() <= kMaxCredential &&
           method.clientId.size() <= kMaxCredential && method.scope.size() <= kMaxCredential &&
           method.clientSecret.size() <= kMaxCredential &&
           std::ranges::all_of(method.issuer, [](char c) { return c > ' ' && c < 0x7F && c != '"' && c != '\\'; });
}

std::unique_ptr<SecurityMethod> makeSolidSignIn(std::uint32_t type) {
    return std::make_unique<SolidSignIn>(type);
}

}  // namespace solidvnc::rfb
