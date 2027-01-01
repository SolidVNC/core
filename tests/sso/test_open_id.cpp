// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <psa/crypto.h>

#include <cstdlib>
#include <future>
#include <map>

#include "signature.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/tcp_stream.h"
#include "solidvnc/base/text.h"
#include "solidvnc/sso/open_id.h"

using namespace solidvnc;
using namespace std::chrono_literals;

namespace {

using Bytes = std::vector<std::uint8_t>;

// The Python library "cryptography" made these values for the text "header.claims".
constexpr const char* kModulus =
    "wghqMGJhEu5I8FTWZ6jketUETq4e6O-13UFLlieWEDogCpx2ocb9nBW9uZr9B3bfJV5ujYdgdVYgpvJPSfE-MEpsjA"
    "0cq07WJiyBI6KGVeTv-7rgA1r4CnTF7EmdUYsEJ46pjaE-vHbwJ7yo2YYDsiwsfby7YI4Ohi5HRv-hhMjUClQN9S-n"
    "ZDSigc5wbOs1kP1TTQJO9S-SfighxJQCaYyzgJQtyjB1XpKLvupmuXPsfeXJqNdOOcyc-xKkv7iTG4EVVzT5OSB6N9"
    "wguJdXRY9Julh0ffaHPQMfrzQNUJ_LgDzgAIvnnfYrgrdW-O5QknYTkOscl1FZVKbvAFzqNQ";
constexpr const char* kRs256 =
    "sC3C84etuEJrnbLCpcjcOmeOR9h2yi3pFSEcSfkk-vSPBnoeMXCh0pkTYUByJiBFbjtdNcWxeDRPDNwS7ic54id97t"
    "AvrBCFYQq57eOApgUWgitxULjcUo3snNRBEmyYbG_rqc76AlsBeFK_2zSN0DQ7kLp_pe02KUWdzIt2clenJz46oA_y"
    "bHcKQbd0NdovDvULZ47Yi42bokHLkbJAjVd3CjUpX5w1l7j0IDswufSws4ukT2WOE0Ozf0gymVUj1nmmiwHMMLP6Bu"
    "AaDv4RU4bygIdvQ1LYDfd0KtZnGNypWyXPFtCHI7rvuPZKx6WRIhUSLyzOM_tBwap8o2_JZw";
constexpr const char* kPs256 =
    "Ip7k2k2f3GZO5BL61E4S0z1vSrxv9ryU9KYwUuR6BJ3HU0tv_LM_8M4_uXmTJgLtAUSM3IdeWsP8oTB62gEN4R0H9K"
    "Bjsmlfs3T96WkczyxOorQPhhDrKxVd7IPNqhEkJlV6cEBaQHaAIItu1nSISErgCEOVsX-8twFK-U36ZNa3R5AHn7YU"
    "M29Te7R5ncD88tmVb_Yy39_WgMtJm-GZhPFKmS0AbsKSajrEGbFFkMQKHuSFaHQar9ig8ma18hc0pH1FpoUN8zp6PC"
    "YnO_vjZUWd2lKaAfZutxF7cXZWrbyxOT598Kwe7QL1FMQQaP1pmDBGMbu5qrvNem2PU7WyJw";

const TokenMethod kMethod{TokenType::OpenIdConnect, "https://id.test/realm", "solidvnc", "openid profile", "extra"};
const SignInBinding kBinding{1, 2, 3};
const auto kNow = std::chrono::system_clock::time_point(1'800'000'000s);

/**
 * Get the bytes of a text.
 * @param text  The text.
 */
std::span<const std::uint8_t> bytesOf(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

/** An account service in memory. It signs with ES256. */
class Service final : public sso::HttpClient {
public:
    Service() {
        sso::sha256("");  // This starts the encryption library.
        psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
        psa_set_key_bits(&attributes, 256);
        psa_set_key_algorithm(&attributes, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
        psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
        REQUIRE(psa_generate_key(&attributes, &key_) == PSA_SUCCESS);
        std::array<std::uint8_t, 65> point{};
        std::size_t size = 0;
        REQUIRE(psa_export_public_key(key_, point.data(), point.size(), &size) == PSA_SUCCESS);
        pages["https://id.test/realm/.well-known/openid-configuration"] =
            R"({"issuer": "https://id.test/realm", "jwks_uri": "https://id.test/keys",
                "token_endpoint": "https://id.test/token", "authorization_endpoint": "https://id.test/auth?x=1"})";
        pages["https://id.test/keys"] = R"({"keys": [{"kty": "oct", "k": "AA"}, {"kty": "EC", "crv": "P-256",
            "kid": "one", "use": "sig", "x": ")" + toBase64Url(std::span(point).subspan(1, 32)) +
                                        R"(", "y": ")" + toBase64Url(std::span(point).subspan(33)) + "\"}]}";
    }
    ~Service() override { psa_destroy_key(key_); }

    sso::HttpResponse send(const std::string& url, const std::string& form) override {
        ++requests;
        lastForm = form;
        const auto page = pages.find(url);
        if (page == pages.end()) return {404, "Not found"};
        return {status, page->second};
    }

    /**
     * Sign a token.
     * @param header  The JSON text of the header.
     * @param claims  The JSON text of the values.
     */
    std::string sign(const std::string& header, const std::string& claims) const {
        const std::string text = toBase64Url(bytesOf(header)) + "." + toBase64Url(bytesOf(claims));
        std::array<std::uint8_t, 64> signature{};
        std::size_t size = 0;
        REQUIRE(psa_sign_message(key_, PSA_ALG_ECDSA(PSA_ALG_SHA_256), bytesOf(text).data(), text.size(),
                                 signature.data(), signature.size(), &size) == PSA_SUCCESS);
        return text + "." + toBase64Url(signature);
    }

    std::map<std::string, std::string> pages;
    std::string lastForm;
    int status = 200;
    int requests = 0;

private:
    psa_key_id_t key_ = PSA_KEY_ID_NULL;
};

constexpr const char* kHeader = R"({"alg": "ES256", "kid": "one"})";

/** The values of a correct token, as names and JSON texts. */
std::map<std::string, std::string> correctClaims() {
    return {{"iss", "\"https://id.test/realm\""},
            {"aud", "\"solidvnc\""},
            {"sub", "\"42\""},
            {"exp", "1800000600"},
            {"iat", "1800000000"},
            {"nonce", "\"" + nonceText(kBinding) + "\""},
            {"preferred_username", "\"sam\""},
            {"email", "\"sam@id.test\""},
            {"email_verified", "true"},
            {"groups", R"(["admins", "staff"])"}};
}

/**
 * Write the values of a token.
 * @param claims  The names and JSON texts.
 */
std::string write(const std::map<std::string, std::string>& claims) {
    std::string text;
    for (const auto& [name, value] : claims) text += (text.empty() ? "{\"" : ", \"") + name + "\": " + value;
    return text + "}";
}

/**
 * Operate as a web browser.
 * @param port  The port of the sign-in.
 * @param path  The path to get.
 * @return The answer.
 */
std::string browse(std::uint16_t port, const std::string& path) {
    const auto stream = TcpStream::connect({"127.0.0.1", port});
    stream->write(bytesOf("GET " + path + " HTTP/1.1\r\nHost: localhost\r\n\r\n"));
    std::string answer;
    std::array<std::uint8_t, 1024> buffer;
    while (const std::size_t count = stream->readSome(buffer)) {
        answer.append(reinterpret_cast<const char*>(buffer.data()), count);
    }
    return answer;
}

/**
 * Get a value from a web address. The value must have no special characters.
 * @param address  The address.
 * @param name     The name.
 */
std::string valueOf(const std::string& address, const std::string& name) {
    const std::size_t start = address.find("&" + name + "=");
    REQUIRE(start != std::string::npos);
    const std::size_t value = start + name.size() + 2;
    return address.substr(value, address.find('&', value) - value);
}

}  // namespace

TEST_CASE("The signature methods") {
    const Bytes key = sso::makeRsaKey(*fromBase64Url(kModulus), Bytes{1, 0, 1});
    CHECK(sso::verifySignature("RS256", key, "header.claims", *fromBase64Url(kRs256)));
    CHECK(sso::verifySignature("PS256", key, "header.claims", *fromBase64Url(kPs256)));
    CHECK_FALSE(sso::verifySignature("RS256", key, "header.claimz", *fromBase64Url(kRs256)));
    CHECK_FALSE(sso::verifySignature("RS256", key, "header.claims", *fromBase64Url(kPs256)));
    CHECK_FALSE(sso::verifySignature("none", key, "header.claims", {}));
    CHECK_FALSE(sso::verifySignature("HS256", key, "header.claims", {}));
    CHECK_FALSE(sso::verifySignature("RS256", {}, "header.claims", {}));
    // RFC 7515, section A.3
    Bytes point{4};
    for (const char* text : {"f83OJ3D2xF1Bg8vub9tLe1gHMzV76e8Tus9uPHvRVEU", "x_FEzRu9m36HLN_tue659LNpXW6pCyStikYjKIWI5a0"}) {
        const Bytes half = *fromBase64Url(text);
        point.insert(point.end(), half.begin(), half.end());
    }
    CHECK(sso::verifySignature(
        "ES256", point,
        "eyJhbGciOiJFUzI1NiJ9.eyJpc3MiOiJqb2UiLA0KICJleHAiOjEzMDA4MTkzODAsDQogImh0dHA6Ly9leGFt"
        "cGxlLmNvbS9pc19yb290Ijp0cnVlfQ",
        *fromBase64Url("DtEhU3ljbEg8L38VWAfUAqOyKAM6-Xx-F4GawxaepmXFCgfTjDxw5djxLa8ISlSApmWQxfKTUJqPP3-Kg6NU1Q")));
}

TEST_CASE("Base64url") {
    CHECK(toBase64Url(Bytes{0xFB, 0xFF}) == "-_8");
    CHECK(fromBase64Url("-_8") == Bytes{0xFB, 0xFF});
    CHECK(fromBase64Url("") == Bytes{});
    for (const char* text : {"A", "-_9", "+/8", "-_8=", "AAAAA"}) CHECK_FALSE(fromBase64Url(text));
}

TEST_CASE("The server accepts a correct ID token") {
    Service service;
    sso::OpenIdVerifier verifier(service, kMethod);
    auto claims = correctClaims();
    SUBCASE("The usual values") {}
    SUBCASE("A list of clients") {
        claims["aud"] = R"(["other", "solidvnc"])";
        claims["azp"] = "\"solidvnc\"";
    }
    const std::string token = service.sign(kHeader, write(claims));
    const sso::OpenIdUser user = verifier.check(bytesOf(token), kBinding, kNow);
    CHECK(user.subject == "42");
    CHECK(user.name == "sam");
    CHECK(user.email == "sam@id.test");
    CHECK(user.emailVerified);
    CHECK(user.groups == std::vector<std::string>{"admins", "staff"});
    CHECK(user.claims == write(claims));
    // The verifier keeps the keys.
    verifier.check(bytesOf(service.sign(R"({"alg": "ES256"})", write(claims))), kBinding, kNow);
    CHECK(service.requests == 2);
}

TEST_CASE("The server refuses an ID token that is not correct") {
    Service service;
    sso::OpenIdVerifier verifier(service, kMethod);
    auto claims = correctClaims();
    std::string header = kHeader;
    SUBCASE("A different service") { claims["iss"] = "\"https://evil.test\""; }
    SUBCASE("A different client") { claims["aud"] = "\"other\""; }
    SUBCASE("A token for a different program") { claims["azp"] = "\"other\""; }
    SUBCASE("A different connection") { claims["nonce"] = "\"" + nonceText({1, 2, 4}) + "\""; }
    SUBCASE("No nonce") { claims.erase("nonce"); }
    SUBCASE("Too old") { claims["exp"] = "1799999000"; }
    SUBCASE("No end") { claims.erase("exp"); }
    SUBCASE("An end that is not a number") { claims["exp"] = "\"1800000600\""; }
    SUBCASE("From the future") { claims["iat"] = "1800009000"; }
    SUBCASE("No user") { claims.erase("sub"); }
    SUBCASE("No signature") { header = R"({"alg": "none"})"; }
    SUBCASE("The public key as a shared secret") { header = R"({"alg": "HS256", "kid": "one"})"; }
    SUBCASE("A different type of key") { header = R"({"alg": "RS256", "kid": "one"})"; }
    SUBCASE("An unknown key") { header = R"({"alg": "ES256", "kid": "two"})"; }
    SUBCASE("Unknown conditions") { header = R"({"alg": "ES256", "kid": "one", "crit": ["x"]})"; }
    const std::string token = service.sign(header, write(claims));
    CHECK_THROWS_AS(verifier.check(bytesOf(token), kBinding, kNow), AuthenticationError);
    CHECK_THROWS_AS(verifier.check(bytesOf(token), kBinding, kNow), AuthenticationError);
    CHECK(service.requests <= 2);  // An incorrect token does not cause more requests.
}

TEST_CASE("The server refuses changed tokens and incorrect services") {
    Service service;
    sso::OpenIdVerifier verifier(service, kMethod);
    std::string token = service.sign(kHeader, write(correctClaims()));
    SUBCASE("A changed value") {
        token.replace(token.find('.') + 3, 1, token[token.find('.') + 3] == 'A' ? "B" : "A");
    }
    SUBCASE("A changed signature") { token[token.size() - 10] = token[token.size() - 10] == 'A' ? 'B' : 'A'; }
    SUBCASE("No text") { token.clear(); }
    SUBCASE("Two parts") { token.resize(token.rfind('.')); }
    SUBCASE("The service has a different name") {
        service.pages["https://id.test/realm/.well-known/openid-configuration"] = R"({"issuer": "https://x.test"})";
    }
    SUBCASE("The keys have no encryption") {
        service.pages["https://id.test/realm/.well-known/openid-configuration"] =
            R"({"issuer": "https://id.test/realm", "jwks_uri": "http://id.test/keys"})";
    }
    SUBCASE("The service has an error") { service.status = 500; }
    CHECK_THROWS_AS(verifier.check(bytesOf(token), kBinding, kNow), AuthenticationError);
}

TEST_CASE("The viewer gets an ID token through the browser") {
    Service service;
    service.pages["https://id.test/token"] = R"({"id_token": "a.b.c", "access_token": "x"})";
    sso::OpenIdSignIn signIn(service, kMethod, kBinding);
    const std::string& address = signIn.address();
    CHECK(address.starts_with("https://id.test/auth?x=1&"));
    CHECK(valueOf(address, "nonce") == nonceText(kBinding));
    CHECK(valueOf(address, "scope") == "openid%20profile");
    const std::string redirect = valueOf(address, "redirect_uri");
    constexpr std::string_view kStart = "http%3A%2F%2Flocalhost%3A";
    REQUIRE(redirect.starts_with(kStart));
    const auto port = static_cast<std::uint16_t>(std::stoi(redirect.substr(kStart.size())));
    const std::string state = valueOf(address, "state");
    auto result = std::async(std::launch::async, [&] { return signIn.wait(); });

    SUBCASE("The user signs in") {
        // A browser also asks for other pages, and a connection can stay empty.
        const auto idle = TcpStream::connect({"127.0.0.1", port});
        CHECK(browse(port, "/favicon.ico").starts_with("HTTP/1.1 404"));
        CHECK(browse(port, "/?code=evil&state=wrong").starts_with("HTTP/1.1 404"));
        CHECK(browse(port, "/?code=c%2Fd%26&state=" + state).starts_with("HTTP/1.1 200"));
        const auto exchange = result.get();
        CHECK(exchange->type() == TokenType::OpenIdConnect);
        const Bytes token = exchange->next({});
        CHECK(std::string(token.begin(), token.end()) == "a.b.c");
        CHECK(service.lastForm.find("code=c%2Fd%26&") != std::string::npos);
        CHECK(valueOf(service.lastForm, "client_secret") == "extra");
        const std::string verifier = valueOf(service.lastForm, "code_verifier");
        CHECK(valueOf(address, "code_challenge") == toBase64Url(sso::sha256(verifier)));
    }
    SUBCASE("The service refuses the user") {
        browse(port, "/?error=access_denied&error_description=Not+today%21&state=" + state);
        CHECK_THROWS_WITH(static_cast<void>(result.get()), "The account service refused the sign-in: Not today!");
    }
    SUBCASE("The user stops") {
        signIn.cancel();
        CHECK_THROWS_AS(static_cast<void>(result.get()), CancelledError);
    }
}

TEST_CASE("The web client of the system refuses an address without encryption") {
    const auto http = sso::makeHttpClient();
    if (http) CHECK_THROWS_AS(http->send("http://127.0.0.1:9/", {}), NetworkError);
}

/** The address of a real account service, or null. CI gives one, because this test needs the internet. */
const char* const kIssuer = std::getenv("SOLIDVNC_OPENID_ISSUER");

TEST_CASE("The web client of the system gets the keys of a real service" * doctest::skip(kIssuer == nullptr)) {
    const auto http = sso::makeHttpClient();
    REQUIRE((http != nullptr));
    sso::OpenIdVerifier verifier(*http, {TokenType::OpenIdConnect, kIssuer, "solidvnc", {}, {}});
    const std::string token = toBase64Url(bytesOf(R"({"alg": "RS256"})")) + ".e30.AAAA";
    CHECK_THROWS_WITH(verifier.check(bytesOf(token), {}), "The signature of the ID token is not correct.");
    CHECK(http->send(std::string(kIssuer) + "/does-not-exist", "a=b").status >= 400);
}
