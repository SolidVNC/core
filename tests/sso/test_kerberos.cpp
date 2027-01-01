// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// tests/interop/kerberos.sh starts a Kerberos server, and sets
// SOLIDVNC_KERBEROS_USER to the user with a ticket for "localhost".
#include <doctest/doctest.h>

#include <cstdlib>

#include "solidvnc/base/error.h"
#include "solidvnc/sso/kerberos.h"

using namespace solidvnc;

namespace {

using Bytes = std::vector<std::uint8_t>;

/** The user of the Kerberos server, or null if there is none. */
const char* const kUser = std::getenv("SOLIDVNC_KERBEROS_USER");

/**
 * Sign in to a server on this computer.
 * @param client  The tokens of the client.
 * @param server  The binding that the server expects.
 * @param rounds  Receives the number of answers of the server.
 */
sso::KerberosUser signIn(TokenExchange& client, const SignInBinding& server, int& rounds) {
    return sso::checkKerberos(client.next({}), server, [&](std::span<const std::uint8_t> answer) {
        ++rounds;
        return client.next(answer);
    });
}

}  // namespace

TEST_CASE("The server refuses data that is not a ticket") {
    const auto noAnswer = [](std::span<const std::uint8_t>) { return Bytes{}; };
    CHECK_THROWS_AS(sso::checkKerberos({}, {}, noAnswer), AuthenticationError);
    CHECK_THROWS_AS(sso::checkKerberos(Bytes(100, 0x60), {}, noAnswer), AuthenticationError);
}

TEST_CASE("There are no tokens without a ticket for the server") {
    CHECK((sso::makeKerberosTokens("unknown.invalid", {}) == nullptr));
}

TEST_CASE("A ticket of a real Kerberos server" * doctest::skip(kUser == nullptr)) {
    CHECK(sso::canCheckKerberos());
    const SignInBinding binding{1, 2, 3};
    const auto client = sso::makeKerberosTokens("localhost", binding);
    REQUIRE((client != nullptr));
    CHECK(client->type() == TokenType::Kerberos);
    int rounds = 0;
    SUBCASE("The same connection") {
        CHECK(signIn(*client, binding, rounds).name == kUser);
        CHECK(rounds == 1);  // The client gets the proof of the server.
        CHECK(client->next({}).empty());
    }
    SUBCASE("A different connection") {
        CHECK_THROWS_AS(signIn(*client, {1, 2, 4}, rounds), AuthenticationError);
        CHECK(rounds == 0);
    }
    SUBCASE("The same token two times") {
        const Bytes token = client->next({});
        const auto exchange = [&](std::span<const std::uint8_t> answer) { return client->next(answer); };
        CHECK(sso::checkKerberos(token, binding, exchange).name == kUser);
        CHECK_THROWS_AS(sso::checkKerberos(token, binding, exchange), AuthenticationError);
    }
}
