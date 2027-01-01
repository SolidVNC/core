// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/sso/open_id.h"

#include <algorithm>
#include <array>
#include <future>
#include <map>
#include <string_view>

#include "json.h"
#include "signature.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::sso {
namespace {

/** The values of a web address or a form, as names and values. */
using Values = std::map<std::string, std::string>;

/** Make a secret random text. */
std::string randomText() {
    std::array<std::uint8_t, 32> data{};
    tls::randomBytes(data);
    return toBase64Url(data);
}

/**
 * Write values in the format of a web address and of a form.
 * @param values  The values.
 */
std::string encodeValues(const Values& values) {
    constexpr std::string_view kDirect = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    constexpr std::string_view kDigits = "0123456789ABCDEF";
    std::string text;
    const auto put = [&](const std::string& value) {
        for (const char c : value) {
            const auto byte = static_cast<unsigned char>(c);
            if (kDirect.find(c) != std::string_view::npos) text += c;
            else (text += '%') += {kDigits[byte >> 4], kDigits[byte & 15]};
        }
    };
    for (const auto& [name, value] : values) {
        if (!text.empty()) text += '&';
        put(name);
        text += '=';
        put(value);
    }
    return text;
}

/**
 * Read one name or value of a web address.
 * @param text  The text.
 */
std::string decodeValue(std::string_view text) {
    const auto digit = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    std::string value;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && digit(text[i + 1]) >= 0 && digit(text[i + 2]) >= 0) {
            value += static_cast<char>(digit(text[i + 1]) * 16 + digit(text[i + 2]));
            i += 2;
        } else {
            value += text[i] == '+' ? ' ' : text[i];
        }
    }
    return value;
}

/**
 * Read the values of a web address.
 * @param text  The part after the question mark.
 */
Values decodeValues(std::string_view text) {
    Values values;
    while (!text.empty()) {
        const std::string_view item = text.substr(0, text.find('&'));
        text.remove_prefix(std::min(item.size() + 1, text.size()));
        const std::size_t equal = std::min(item.find('='), item.size());
        values[decodeValue(item.substr(0, equal))] =
            decodeValue(item.substr(std::min(equal + 1, item.size())));
    }
    return values;
}

/**
 * Get a JSON text from a web server.
 * @param http  Sends the request.
 * @param url   The address.
 * @param form  The data of a form, or an empty text.
 */
Json request(HttpClient& http, const std::string& url, const std::string& form = {}) {
    const HttpResponse response = http.send(url, form);
    if (response.status == 200) return Json::parse(response.body);
    std::string reason = "The account service gave the error " + std::to_string(response.status) + ".";
    if (response.body.starts_with('{')) {
        // The OAuth errors have a text for a person.
        const std::string text = Json::parse(response.body)["error_description"].text();
        if (!text.empty()) reason += " " + text;
    }
    throw AuthenticationError(reason);
}

/** The addresses of an account service. */
class Discovery {
public:
    /**
     * Get the addresses.
     * @param http    Sends the request.
     * @param issuer  The address of the account service.
     */
    Discovery(HttpClient& http, const std::string& issuer) {
        std::string url = issuer;
        if (url.ends_with('/')) url.pop_back();
        values_ = request(http, url + "/.well-known/openid-configuration");
        if (values_["issuer"].text() != issuer) {
            throw AuthenticationError("The account service has a different name: " + values_["issuer"].text());
        }
    }

    /**
     * Get one address.
     * @param name  The name, for example "token_endpoint".
     */
    const std::string& address(const char* name) const {
        const std::string& value = values_[name].text();
        if (!value.starts_with("https://")) {
            throw AuthenticationError(std::string("The account service has no safe address for ") + name + ".");
        }
        return value;
    }

private:
    Json values_;
};

/** The longest request of a browser that we read. */
constexpr std::size_t kMaxRequest = 16 * 1024;

/**
 * Read the first line of a web request.
 * @param stream  The connection.
 */
std::string readRequestLine(Stream& stream) {
    // Read the full header. If not, the browser can lose the answer.
    std::string text;
    std::array<std::uint8_t, 1024> buffer;
    while (text.size() < kMaxRequest && text.find("\r\n\r\n") == std::string::npos) {
        const std::size_t count = stream.readSome(buffer);
        if (count == 0) break;
        text.append(reinterpret_cast<const char*>(buffer.data()), count);
    }
    return text.substr(0, text.find("\r\n"));
}

/**
 * Send a page to the browser.
 * @param stream  The connection.
 * @param status  The status of the answer, for example "200 OK".
 * @param text    The text of the page.
 */
void sendPage(Stream& stream, std::string_view status, std::string_view text) {
    std::string page = "<!DOCTYPE html><html lang=\"en\"><meta charset=\"utf-8\"><title>SolidVNC</title>"
                       "<body style=\"font:16px sans-serif;margin:3em\"><p>";
    page.append(text).append("</p></body></html>");
    std::string answer = "HTTP/1.1 ";
    answer.append(status).append("\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n"
                                 "Cache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nContent-Length: ");
    answer += std::to_string(page.size()) + "\r\n\r\n" + page;
    stream.write({reinterpret_cast<const std::uint8_t*>(answer.data()), answer.size()});
}

/**
 * Change the base64url text of a token to bytes.
 * @param text  The text.
 */
std::vector<std::uint8_t> decode(std::string_view text) {
    auto data = fromBase64Url(text);
    if (!data) throw AuthenticationError("The ID token is not correct.");
    return std::move(*data);
}

/**
 * Read a JSON part of a token.
 * @param text  The base64url text.
 * @param json  Receives the JSON text.
 */
Json decodeJson(std::string_view text, std::string& json) {
    const std::vector<std::uint8_t> data = decode(text);
    json.assign(data.begin(), data.end());
    return Json::parse(json);
}

/**
 * Tell if a value is equal to a text, or is a list that contains it.
 * @param value  The value.
 * @param text   The text.
 */
bool contains(const Json& value, std::string_view text) {
    if (value.type() == Json::Type::Text) return value.text() == text;
    return std::ranges::any_of(value.items(), [&](const Json& item) {
        return item.type() == Json::Type::Text && item.text() == text;
    });
}

}  // namespace

// --- OpenIdSignIn ---

OpenIdSignIn::OpenIdSignIn(HttpClient& http, const TokenMethod& method, const SignInBinding& binding)
    : http_(http), method_(method), listener_({"127.0.0.1", 0}),
      // Microsoft accepts only the name, and not the address.
      redirect_("http://localhost:" + std::to_string(listener_.port()) + "/"), state_(randomText()),
      verifier_(randomText()) {
    const Discovery service(http, method.issuer);
    tokenAddress_ = service.address("token_endpoint");
    address_ = service.address("authorization_endpoint");
    address_ += address_.find('?') == std::string::npos ? '?' : '&';
    address_ += encodeValues({{"response_type", "code"},
                              {"client_id", method.clientId},
                              {"redirect_uri", redirect_},
                              {"scope", method.scope.empty() ? "openid" : method.scope},
                              {"state", state_},
                              {"nonce", nonceText(binding)},
                              {"code_challenge", toBase64Url(sha256(verifier_))},
                              {"code_challenge_method", "S256"}});
}

OpenIdSignIn::~OpenIdSignIn() { wipe(verifier_); }

std::shared_ptr<TokenExchange> OpenIdSignIn::wait() {
    std::optional<std::string> code;
    while (!code) {
        const std::unique_ptr<TcpStream> stream = listener_.accept();
        if (!stream) throw CancelledError("The user stopped the sign-in.");
        code = readCode(*stream);
    }
    Values form{{"grant_type", "authorization_code"},
                {"code", *code},
                {"redirect_uri", redirect_},
                {"client_id", method_.clientId},
                {"code_verifier", verifier_}};
    if (!method_.clientSecret.empty()) form["client_secret"] = method_.clientSecret;
    const Json answer = request(http_, tokenAddress_, encodeValues(form));
    const std::string& token = answer["id_token"].text();
    if (token.empty() || token.size() > kMaxToken) {
        throw AuthenticationError("The account service gave no ID token that SolidVNC can use.");
    }
    return std::make_shared<SingleToken>(TokenType::OpenIdConnect,
                                         std::vector<std::uint8_t>(token.begin(), token.end()));
}

std::optional<std::string> OpenIdSignIn::readCode(Stream& stream) const {
    // A browser can open more connections and send nothing on them.
    constexpr auto kMaxTime = std::chrono::seconds(2);
    auto line = std::async(std::launch::async, [&] { return readRequestLine(stream); });
    if (line.wait_for(kMaxTime) != std::future_status::ready) stream.shutdown();
    try {
        const std::string request = line.get();
        constexpr std::string_view kStart = "GET /?";
        const Values values =
            request.starts_with(kStart)
                ? decodeValues(std::string_view(request).substr(0, request.rfind(' ')).substr(kStart.size()))
                : Values();
        const auto get = [&](const char* name) {
            const auto found = values.find(name);
            return found == values.end() ? std::string() : found->second;
        };
        // Any program or web page can send a request to this port.
        if (get("state") != state_) {
            sendPage(stream, "404 Not Found", "This page does not exist.");
            return std::nullopt;
        }
        const std::string code = get("code");
        try {
            if (code.empty()) sendPage(stream, "200 OK", "The sign-in did not succeed. Go back to SolidVNC.");
            else sendPage(stream, "200 OK", "Close this page and go back to SolidVNC.");
        } catch (const Error&) {
            // The code is here, and only the page is not.
        }
        if (!code.empty()) return code;
        const std::string reason = get("error_description");
        throw AuthenticationError("The account service refused the sign-in: " +
                                  (reason.empty() ? get("error") : reason));
    } catch (const AuthenticationError&) {
        throw;
    } catch (const Error&) {
        return std::nullopt;  // The browser closed the connection.
    }
}

// --- OpenIdVerifier ---

/** A public key of the service. */
struct OpenIdVerifier::Key {
    std::string id;
    std::string type;
    std::vector<std::uint8_t> data;
};

OpenIdVerifier::OpenIdVerifier(HttpClient& http, TokenMethod method) : http_(http), method_(std::move(method)) {}
OpenIdVerifier::~OpenIdVerifier() = default;

OpenIdUser OpenIdVerifier::check(std::span<const std::uint8_t> token, const SignInBinding& binding,
                                 std::chrono::system_clock::time_point now) {
    const std::string_view text(reinterpret_cast<const char*>(token.data()), token.size());
    const std::size_t first = text.find('.');
    const std::size_t second = first == std::string_view::npos ? first : text.find('.', first + 1);
    if (second == std::string_view::npos) throw AuthenticationError("The ID token is not correct.");

    std::string json;
    const Json header = decodeJson(text.substr(0, first), json);
    const std::string& algorithm = header["alg"].text();
    const std::string type(keyType(algorithm));
    if (type.empty()) throw AuthenticationError("The ID token has an unknown signature method: " + algorithm);
    if (header["crit"].type() != Json::Type::Null) throw AuthenticationError("The ID token has unknown conditions.");
    const std::vector<std::uint8_t> signature = decode(text.substr(second + 1));
    const auto signedByKey = [&](const Key& key) {
        return verifySignature(algorithm, key.data, text.substr(0, second), signature);
    };
    if (!std::ranges::any_of(findKeys(header["kid"].text(), type), signedByKey)) {
        throw AuthenticationError("The signature of the ID token is not correct.");
    }

    const Json claims = decodeJson(text.substr(first + 1, second - first - 1), json);
    const auto refuseIf = [](bool bad, const char* reason) {
        if (bad) throw AuthenticationError(std::string("The ID token is not for this connection: ") + reason);
    };
    refuseIf(claims["iss"].text() != method_.issuer, "the account service");
    refuseIf(!contains(claims["aud"], method_.clientId), "the client ID");
    const Json& party = claims["azp"];
    refuseIf(party.type() != Json::Type::Null && party.text() != method_.clientId, "the authorized party");
    refuseIf(claims["nonce"].text() != nonceText(binding), "the nonce");
    // The clocks of two computers are not exactly the same.
    constexpr double kTolerance = 300;
    const auto seconds =
        static_cast<double>(std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count());
    refuseIf(!(claims["exp"].number() > seconds - kTolerance), "the end time");
    refuseIf(claims["iat"].number() > seconds + kTolerance, "the start time");
    refuseIf(claims["nbf"].number() > seconds + kTolerance, "the start time");
    refuseIf(claims["sub"].text().empty(), "the user");

    OpenIdUser user{claims["sub"].text(),
                    claims["preferred_username"].text(),
                    claims["email"].text(),
                    claims["email_verified"].isTrue(),
                    {},
                    std::move(json)};
    for (const Json& group : claims["groups"].items()) {
        if (!group.text().empty()) user.groups.push_back(group.text());
    }
    return user;
}

std::vector<OpenIdVerifier::Key> OpenIdVerifier::findKeys(const std::string& id, const std::string& type) {
    const auto search = [&] {
        std::vector<Key> found;
        std::ranges::copy_if(keys_, std::back_inserter(found), [&](const Key& key) {
            return key.type == type && (id.empty() || key.id == id);
        });
        return found;
    };
    // The service changes its keys. A client can send any number of a key,
    // thus an unknown one must not cause many requests.
    constexpr auto kMaxAge = std::chrono::hours(1);
    constexpr auto kMinAge = std::chrono::minutes(1);
    const std::scoped_lock lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    std::vector<Key> found = search();
    if (!loaded_ || now - *loaded_ > kMaxAge || (found.empty() && now - *loaded_ > kMinAge)) {
        loadKeys();
        found = search();
    }
    return found;
}

void OpenIdVerifier::loadKeys() {
    const Json set = request(http_, Discovery(http_, method_.issuer).address("jwks_uri"));
    std::vector<Key> keys;
    for (const Json& item : set["keys"].items()) {
        const std::string& use = item["use"].text();
        if (!use.empty() && use != "sig") continue;
        Key key{item["kid"].text(), item["kty"].text(), {}};
        if (key.type == "RSA") {
            key.data = makeRsaKey(decode(item["n"].text()), decode(item["e"].text()));
        } else if (key.type == "EC" && item["crv"].text() == "P-256") {
            const std::vector<std::uint8_t> x = decode(item["x"].text());
            const std::vector<std::uint8_t> y = decode(item["y"].text());
            key.data.push_back(4);
            key.data.insert(key.data.end(), x.begin(), x.end());
            key.data.insert(key.data.end(), y.begin(), y.end());
        } else {
            continue;
        }
        keys.push_back(std::move(key));
    }
    keys_ = std::move(keys);
    loaded_ = std::chrono::steady_clock::now();
}

}  // namespace solidvnc::sso
