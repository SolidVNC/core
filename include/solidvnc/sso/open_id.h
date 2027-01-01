// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Single sign-on with OpenID Connect. docs/sign-in.md gives the setup.
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "solidvnc/base/sign_in.h"
#include "solidvnc/base/tcp_listener.h"
#include "solidvnc/sso/http.h"

namespace solidvnc::sso {

/** The sign-in of a viewer in the web browser. Make one object for each sign-in. */
class OpenIdSignIn {
public:
    /**
     * Get the addresses of the account service, and prepare the sign-in.
     * @param http     Sends the requests. It must exist longer than this object.
     * @param method   One of CredentialRequest::tokens.
     * @param binding  CredentialRequest::binding.
     * @throws NetworkError         The account service does not answer.
     * @throws AuthenticationError  The answer of the account service is not correct.
     */
    OpenIdSignIn(HttpClient& http, const TokenMethod& method, const SignInBinding& binding);
    ~OpenIdSignIn();

    /** Get the address to open in the web browser of the user. */
    const std::string& address() const noexcept { return address_; }

    /**
     * Wait until the user completes the sign-in in the browser.
     * @return The object for Credentials::token.
     * @throws CancelledError       cancel() stopped the sign-in.
     * @throws AuthenticationError  The account service refused the user. The message tells why.
     * @throws NetworkError         The account service does not answer.
     */
    std::shared_ptr<TokenExchange> wait();

    /** Stop wait(). Any thread can call this function. */
    void cancel() noexcept { listener_.stop(); }

private:
    /**
     * Read a request of the browser, and answer it.
     * @param stream  The connection.
     * @return The code of the account service, or nothing for a different request.
     */
    std::optional<std::string> readCode(Stream& stream) const;

    HttpClient& http_;
    const TokenMethod method_;
    TcpListener listener_;
    std::string redirect_;  ///< The local address that the browser opens at the end.
    std::string state_;     ///< It shows that a request is for this sign-in.
    std::string verifier_;  ///< The secret of PKCE.
    std::string tokenAddress_;
    std::string address_;
};

/** A user whose ID token is correct. */
struct OpenIdUser {
    /**
     * The number of the user at the account service. Only this value never
     * changes, and no different user gets it.
     */
    std::string subject;

    std::string name;            ///< "preferred_username". Some services let the user change it.
    std::string email;           ///< The address, or an empty text.
    bool emailVerified = false;  ///< The service says that the address is that of the user.
    std::vector<std::string> groups;  ///< "groups", if the service gives them.
    std::string claims;               ///< All values of the token, as JSON text.
};

/** Examines the ID tokens of one account service. All functions are safe in all threads. */
class OpenIdVerifier {
public:
    /**
     * Keep the values. The first check() gets the keys of the service.
     * @param http    Sends the requests. It must exist longer than this object.
     * @param method  The method from ServerOptions::tokens.
     */
    OpenIdVerifier(HttpClient& http, TokenMethod method);
    ~OpenIdVerifier();

    /**
     * Examine a token. Any user of the service can have a correct token, thus
     * the server must then examine if this user can connect.
     * @param token    SignInAttempt::token().
     * @param binding  SignInAttempt::binding().
     * @param now      The time.
     * @throws AuthenticationError  The token is not correct. The message is for
     *                              the log of the server, and not for the client.
     * @throws NetworkError         The account service does not answer.
     */
    OpenIdUser check(std::span<const std::uint8_t> token, const SignInBinding& binding,
                     std::chrono::system_clock::time_point now = std::chrono::system_clock::now());

private:
    struct Key;

    /**
     * Find the keys that can have signed a token, and get new keys if necessary.
     * @param id    The number of the key, or an empty text.
     * @param type  "RSA" or "EC".
     */
    std::vector<Key> findKeys(const std::string& id, const std::string& type);

    /** Get the keys of the service. The caller has the lock. */
    void loadKeys();

    HttpClient& http_;
    const TokenMethod method_;
    std::mutex mutex_;  ///< Protects the values below.
    std::vector<Key> keys_;
    std::optional<std::chrono::steady_clock::time_point> loaded_;  ///< The time of the last request.
};

}  // namespace solidvnc::sso
