// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The sign-in data that the server reads, with one class for each method.
#pragma once

#include <array>
#include <chrono>
#include <functional>
#include <string>
#include <string_view>

#include "connection.h"
#include "solidvnc/rfb/server_session.h"

namespace solidvnc::rfb {

/** The sign-in data of all methods. A derived class adds the password or the token. */
class Attempt : public SignInAttempt {
public:
    /**
     * Make the data.
     * @param method    The method.
     * @param security  The protection of the connection. It must exist longer than the attempt.
     */
    Attempt(SignInMethod method, const SecurityInfo& security)
        : method_(method), security_(security) {}
    ~Attempt() override;
    Attempt(const Attempt&) = delete;
    Attempt& operator=(const Attempt&) = delete;

    SignInMethod method() const noexcept override { return method_; }
    const SecurityInfo& security() const noexcept override { return security_; }
    const std::string& userName() const noexcept override { return userName_; }
    const std::string& password() const noexcept override { return password_; }
    bool matches(std::string_view known) const override;

protected:
    SignInMethod method_;
    std::string userName_;
    std::string password_;

private:
    const SecurityInfo& security_;
};

/** A user name and a password. */
class UserNameAttempt final : public Attempt {
public:
    /**
     * Read the data.
     * @param reader    The data from the client.
     * @param security  The protection of the connection.
     */
    UserNameAttempt(ByteReader& reader, const SecurityInfo& security);
};

/** The old VNC password: the client encrypts a random challenge with it. */
class VncPasswordAttempt final : public Attempt {
public:
    /**
     * Send a challenge and read the answer.
     * @param connection  The connection to the client.
     * @param security    The protection of the connection.
     */
    VncPasswordAttempt(Connection& connection, const SecurityInfo& security);

    bool matches(std::string_view known) const override;

private:
    std::array<std::uint8_t, 16> challenge_{};
    std::array<std::uint8_t, 16> answer_{};
};

/** The sign-in between two SolidVNC computers. docs/sign-in.md gives the messages. */
class SolidAttempt final : public Attempt {
public:
    /**
     * Does an action that waits for the person at the client. It gives the
     * person sufficient time, but it has a limit.
     */
    using Wait = std::function<void(const std::function<void()>& action)>;

    /**
     * Send the methods, and read the data of the one that the client selects.
     * @param connection   The connection to the client.
     * @param security     The protection of the connection.
     * @param credentials  The certificate of the server.
     * @param options      The settings of the server.
     * @param wait         Operates the steps after this one.
     */
    SolidAttempt(Connection& connection, const SecurityInfo& security,
                 const tls::Credentials& credentials, const ServerOptions& options, Wait wait);

    std::span<const std::uint8_t> token() const noexcept override { return token_; }
    SignInBinding binding() const override;
    std::vector<std::uint8_t> continueToken(std::span<const std::uint8_t> answer) const override;
    std::optional<std::vector<std::string>> ask(const SignInQuestions& questions) const override;

private:
    Connection& connection_;
    const tls::Credentials& credentials_;
    Wait wait_;
    std::array<std::uint8_t, 32> random_{};
    std::vector<std::uint8_t> token_;
};

}  // namespace solidvnc::rfb
