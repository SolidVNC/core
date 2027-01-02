// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The sign-in between two SolidVNC computers: single sign-on, and questions
// of the server. docs/sign-in.md gives the rules.
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace solidvnc {

/** The single sign-on methods. */
enum class TokenType : std::uint8_t {
    Kerberos = 2,       ///< The account of a Windows domain or of a Kerberos realm.
    OpenIdConnect = 3,  ///< The web page of an account service.
};

/** A single sign-on method that a server accepts. */
struct TokenMethod {
    TokenType type = TokenType::Kerberos;

    // Only OpenID Connect uses these values.
    std::string issuer;    ///< The address of the account service. It starts with "https://".
    std::string clientId;  ///< The number of SolidVNC at the account service.
    std::string scope;     ///< The values to ask for, for example "openid profile".

    /**
     * Some services, for example Google, also give a secret to programs on a
     * computer. All clients get it, thus it is not really secret.
     */
    std::string clientSecret{};

    bool operator==(const TokenMethod&) const = default;
};

/**
 * A value that connects a token to one connection with one server. It prevents
 * that a server uses the token of its client at a different server.
 */
using SignInBinding = std::array<std::uint8_t, 32>;

/**
 * Change a binding to the text for the "nonce" value of OpenID Connect. The
 * text is base64url without padding.
 * @param binding  The binding.
 */
std::string nonceText(const SignInBinding& binding);

/** Makes the tokens of one sign-in. A viewer has one class for each method. */
class TokenExchange {
public:
    virtual ~TokenExchange() = default;

    /** Get the method. */
    virtual TokenType type() const noexcept = 0;

    /**
     * Make the next token. An exception of this function stops the session.
     * @param answer  The answer of the server to the token before. It is empty at the first call.
     * @return The token, with up to kMaxToken bytes. It can be empty after the first call.
     */
    virtual std::vector<std::uint8_t> next(std::span<const std::uint8_t> answer) = 0;
};

/**
 * The client side of a sign-in that also makes keys. The two sides then use
 * these keys to encrypt their next messages.
 */
class SealedSignIn {
public:
    virtual ~SealedSignIn() = default;

    /**
     * Read a token of the server.
     * @param token  The token. It is empty at the start.
     * @return The token for the server. It is empty if there is no more data.
     * @throws AuthenticationError  The token is not correct, or there is no ticket.
     */
    virtual std::vector<std::uint8_t> next(std::span<const std::uint8_t> token) = 0;

    /** Tell if this side has all of the data that it needs. Then seal() and unseal() are available. */
    bool complete() const noexcept { return complete_; }

    /**
     * Encrypt and sign a message for the server.
     * @param message  The message.
     */
    virtual std::vector<std::uint8_t> seal(std::span<const std::uint8_t> message) = 0;

    /**
     * Decrypt a message of the server and examine its signature.
     * @param message  The message.
     * @throws EncryptionError  The signature is not correct.
     */
    virtual std::vector<std::uint8_t> unseal(std::span<const std::uint8_t> message) = 0;

protected:
    bool complete_ = false;
};

/** A token that is complete at the start, for example that of OpenID Connect. */
class SingleToken final : public TokenExchange {
public:
    /**
     * Keep a token.
     * @param type   The method.
     * @param token  The token.
     */
    SingleToken(TokenType type, std::vector<std::uint8_t> token) : type_(type), token_(std::move(token)) {}

    TokenType type() const noexcept override { return type_; }
    std::vector<std::uint8_t> next(std::span<const std::uint8_t>) override { return std::exchange(token_, {}); }

private:
    TokenType type_;
    std::vector<std::uint8_t> token_;
};

/** The longest token, in bytes. */
inline constexpr std::size_t kMaxToken = 0xFFFF;

/** One question of the server during the sign-in. */
struct SignInQuestion {
    std::string text;     ///< The UTF-8 text, for example "Code from your telephone".
    bool secret = false;  ///< Do not show the answer while the user types it.

    bool operator==(const SignInQuestion&) const = default;
};

/** The questions that the server asks at the same time. */
struct SignInQuestions {
    std::string text;  ///< The UTF-8 text above the questions. It can be empty.

    /** Up to kMaxQuestions questions. With none, the user only reads the text and continues. */
    std::vector<SignInQuestion> questions;

    bool operator==(const SignInQuestions&) const = default;
};

inline constexpr std::size_t kMaxQuestions = 8;
inline constexpr std::size_t kMaxQuestionText = 4096;  ///< The longest text, in bytes.
inline constexpr std::size_t kMaxAnswer = 1024;        ///< The longest answer, in bytes.

}  // namespace solidvnc
