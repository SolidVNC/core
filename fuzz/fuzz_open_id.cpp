// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for the ID tokens of OpenID Connect, and for the JSON text in
// the keys of the account service.
#include <algorithm>
#include <cstdint>
#include <span>
#include <string>

#include "solidvnc/base/error.h"
#include "solidvnc/sso/open_id.h"

using namespace solidvnc;

namespace {

/** An account service with the keys of the test. */
class Service final : public sso::HttpClient {
public:
    /**
     * Keep the keys.
     * @param keys  The JSON text.
     */
    explicit Service(std::string keys) : keys_(std::move(keys)) {}

    sso::HttpResponse send(const std::string& url, const std::string&) override {
        if (url == "https://id/keys") return {200, keys_};
        return {200, R"({"issuer": "https://id", "jwks_uri": "https://id/keys"})"};
    }

private:
    std::string keys_;
};

}  // namespace

/**
 * Do one test.
 * @param data  The keys, a zero byte and the token.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> all(data, size);
    const auto end = std::find(all.begin(), all.end(), 0);
    Service service(std::string(all.begin(), end));
    sso::OpenIdVerifier verifier(service, {TokenType::OpenIdConnect, "https://id", "id", {}, {}});
    try {
        verifier.check(all.subspan(static_cast<std::size_t>(end == all.end() ? size : end - all.begin() + 1)), {});
        __builtin_trap();  // No input can have a correct signature and the correct nonce.
    } catch (const AuthenticationError&) {
        // This is the correct result.
    }
    return 0;
}
