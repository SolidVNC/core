// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/sso/kerberos.h"

#include <utility>

#include "kerberos_context.h"

namespace solidvnc::sso {
namespace {

/** More tokens than Kerberos has. */
constexpr int kMaxRounds = 4;

/** The tokens of the client side. */
class KerberosTokens final : public TokenExchange {
public:
    /**
     * Keep the objects.
     * @param context  The client side.
     * @param first    Its first token.
     */
    KerberosTokens(std::unique_ptr<KerberosContext> context, std::vector<std::uint8_t> first)
        : context_(std::move(context)), first_(std::move(first)) {}

    TokenType type() const noexcept override { return TokenType::Kerberos; }

    std::vector<std::uint8_t> next(std::span<const std::uint8_t> answer) override {
        if (!first_.empty()) return std::exchange(first_, {});
        if (context_->complete()) return {};
        return context_->next(answer);
    }

private:
    std::unique_ptr<KerberosContext> context_;
    std::vector<std::uint8_t> first_;
};

/** A sign-in whose first token is ready. */
class ReadySignIn final : public SealedSignIn {
public:
    /**
     * Keep the objects.
     * @param context  The client side.
     * @param first    Its first token.
     */
    ReadySignIn(std::unique_ptr<KerberosContext> context, std::vector<std::uint8_t> first)
        : context_(std::move(context)), first_(std::move(first)) {}

    std::vector<std::uint8_t> next(std::span<const std::uint8_t> token) override {
        if (!first_.empty()) return std::exchange(first_, {});
        std::vector<std::uint8_t> answer = context_->next(token);
        complete_ = context_->complete();
        return answer;
    }
    std::vector<std::uint8_t> seal(std::span<const std::uint8_t> message) override {
        return context_->seal(message);
    }
    std::vector<std::uint8_t> unseal(std::span<const std::uint8_t> message) override {
        return context_->unseal(message);
    }

private:
    std::unique_ptr<KerberosContext> context_;
    std::vector<std::uint8_t> first_;
};

}  // namespace

std::unique_ptr<SealedSignIn> makePasswordSignIn(const std::string& service, const std::string& host,
                                                 const PasswordAccount& account) {
    try {
        auto context = openPasswordClient(service, host, account);
        if (!context) return nullptr;
        std::vector<std::uint8_t> first = context->next({});
        if (first.empty()) return nullptr;
        return std::make_unique<ReadySignIn>(std::move(context), std::move(first));
    } catch (const PasswordError&) {
        throw;
    } catch (const AuthenticationError&) {
        return nullptr;  // The domain does not know the server, or this computer cannot find the domain.
    }
}

std::shared_ptr<TokenExchange> makeKerberosTokens(const std::string& host, const SignInBinding& binding) {
    try {
        auto context = openKerberosClient(host, binding);
        if (!context) return nullptr;
        std::vector<std::uint8_t> first = context->next({});
        // A ticket for a user in very many groups can be too long.
        if (first.empty() || first.size() > kMaxToken) return nullptr;
        return std::make_shared<KerberosTokens>(std::move(context), std::move(first));
    } catch (const AuthenticationError&) {
        return nullptr;  // The user has no account there. This is usual.
    }
}

bool canCheckKerberos() {
    try {
        return openKerberosServer({}) != nullptr;
    } catch (const AuthenticationError&) {
        return false;  // Windows has Kerberos, but this computer has no account for it.
    }
}

KerberosUser checkKerberos(std::span<const std::uint8_t> token, const SignInBinding& binding,
                           const std::function<std::vector<std::uint8_t>(std::span<const std::uint8_t>)>& exchange) {
    const auto context = openKerberosServer(binding);
    if (!context) throw AuthenticationError("This computer has no Kerberos.");
    std::vector<std::uint8_t> received(token.begin(), token.end());
    for (int round = 0; round < kMaxRounds; ++round) {
        const std::vector<std::uint8_t> answer = context->next(received);
        // The last answer shows the client that this is the correct server.
        if (!context->complete() || !answer.empty()) received = exchange(answer);
        if (context->complete()) return context->user();
    }
    throw AuthenticationError("The Kerberos sign-in has too many steps.");
}

}  // namespace solidvnc::sso
