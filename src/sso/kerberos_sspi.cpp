// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Kerberos with SSPI, from Windows 2000. Windows 95 and NT 4.0 do not have it,
// thus the program loads the functions at the first use.
#include <windows.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>

#include "kerberos_context.h"
#include "solidvnc/base/unicode.h"

namespace solidvnc::sso {
namespace {

// The types and the numbers of the public interface of SSPI. Not all of our
// compilers have its header.

/** CredHandle and CtxtHandle */
struct SspiHandle {
    ULONG_PTR lower = 0;
    ULONG_PTR upper = 0;
};
/** SecBuffer */
struct Buffer {
    ULONG size = 0;
    ULONG type = 0;
    void* data = nullptr;
};
/** SecPkgContext_Sizes */
struct Sizes {
    ULONG token = 0;
    ULONG signature = 0;
    ULONG block = 0;
    ULONG trailer = 0;
};
/** SEC_WINNT_AUTH_IDENTITY_EXW */
struct Identity {
    ULONG version = 0x200;
    ULONG size = sizeof(Identity);
    const wchar_t* user = nullptr;
    ULONG userLength = 0;
    const wchar_t* domain = nullptr;
    ULONG domainLength = 0;
    const wchar_t* password = nullptr;
    ULONG passwordLength = 0;
    ULONG flags = 2;  ///< Unicode.
    const wchar_t* packages = nullptr;
    ULONG packagesLength = 0;
};
/** SecBufferDesc */
struct BufferList {
    ULONG version = 0;
    ULONG count = 0;
    Buffer* buffers = nullptr;
};
/** SEC_CHANNEL_BINDINGS, and then the application data */
struct Bindings {
    ULONG initiatorType = 0, initiatorSize = 0, initiatorOffset = 0;
    ULONG acceptorType = 0, acceptorSize = 0, acceptorOffset = 0;
    ULONG applicationSize = sizeof(SignInBinding);
    ULONG applicationOffset = 8 * sizeof(ULONG);
    SignInBinding application{};
};
static_assert(sizeof(Bindings) == 64);

constexpr ULONG kDataBuffer = 1;
constexpr ULONG kTokenBuffer = 2;
constexpr ULONG kPaddingBuffer = 9;
constexpr ULONG kStreamBuffer = 10;
constexpr ULONG kBindingsBuffer = 14;

constexpr ULONG kOutbound = 2;
constexpr ULONG kInbound = 1;
constexpr ULONG kNativeData = 16;  ///< SECURITY_NATIVE_DREP
constexpr ULONG kSizes = 0;        ///< SECPKG_ATTR_SIZES
constexpr ULONG kNames = 1;        ///< SECPKG_ATTR_NAMES

// The client and the server have the same numbers, but not for the integrity.
constexpr ULONG kMutual = 0x2;
constexpr ULONG kReplay = 0x4;
constexpr ULONG kSequence = 0x8;
constexpr ULONG kConfidential = 0x10;
constexpr ULONG kClientIntegrity = 0x10000;
constexpr ULONG kServerIntegrity = 0x20000;
constexpr ULONG kFlags = kMutual | kReplay | kSequence;

constexpr LONG kContinue = 0x00090312;        ///< SEC_I_CONTINUE_NEEDED
constexpr LONG kComplete = 0x00090313;        ///< SEC_I_COMPLETE_NEEDED
constexpr LONG kCompleteContinue = 0x00090314;
constexpr LONG kWrongPassword = static_cast<LONG>(0x8009030CUL);  ///< SEC_E_LOGON_DENIED

/** The functions of Windows. */
class Library {
public:
    /** Get the library. Its functions are null if this version of Windows has none. */
    static const Library& get() {
        static const Library library;
        return library;
    }

    explicit operator bool() const noexcept { return complete_; }

    LONG(WINAPI* acquire)(wchar_t*, wchar_t*, ULONG, void*, void*, void*, void*, SspiHandle*, LARGE_INTEGER*) = nullptr;
    LONG(WINAPI* freeCredentials)(SspiHandle*) = nullptr;
    LONG(WINAPI* startContext)(SspiHandle*, SspiHandle*, wchar_t*, ULONG, ULONG, ULONG, BufferList*, ULONG,
                               SspiHandle*, BufferList*, ULONG*, LARGE_INTEGER*) = nullptr;
    LONG(WINAPI* acceptContext)(SspiHandle*, SspiHandle*, BufferList*, ULONG, ULONG, SspiHandle*, BufferList*,
                                ULONG*, LARGE_INTEGER*) = nullptr;
    LONG(WINAPI* deleteContext)(SspiHandle*) = nullptr;
    LONG(WINAPI* queryContext)(SspiHandle*, ULONG, void*) = nullptr;
    LONG(WINAPI* queryToken)(SspiHandle*, HANDLE*) = nullptr;
    LONG(WINAPI* freeBuffer)(void*) = nullptr;

    // Windows 2000 does not have these two.
    LONG(WINAPI* encrypt)(SspiHandle*, ULONG, BufferList*, ULONG) = nullptr;
    LONG(WINAPI* decrypt)(SspiHandle*, BufferList*, ULONG, ULONG*) = nullptr;

private:
    Library() {
        library_ = LoadLibraryA("secur32.dll");
        if (library_ == nullptr) return;
        complete_ = load(acquire, "AcquireCredentialsHandleW") && load(freeCredentials, "FreeCredentialsHandle") &&
                    load(startContext, "InitializeSecurityContextW") &&
                    load(acceptContext, "AcceptSecurityContext") && load(deleteContext, "DeleteSecurityContext") &&
                    load(queryContext, "QueryContextAttributesW") &&
                    load(queryToken, "QuerySecurityContextToken") && load(freeBuffer, "FreeContextBuffer");
        if (!load(encrypt, "EncryptMessage") || !load(decrypt, "DecryptMessage")) encrypt = nullptr;
    }

    /**
     * Find a function.
     * @param function  Receives the address.
     * @param name      The name.
     * @return False if Windows does not have it.
     */
    template <class Function>
    bool load(Function& function, const char* name) {
        function = reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(library_, name)));
        return function != nullptr;
    }

    HMODULE library_ = nullptr;
    bool complete_ = false;
};

/** The two sides of a Kerberos sign-in. */
class SspiContext : public KerberosContext {
public:
    /**
     * Get an account.
     * @param binding   The binding.
     * @param use       kOutbound for the client, or kInbound for the server.
     * @param package   The method.
     * @param identity  The account, or null for the account of this process.
     */
    SspiContext(const SignInBinding& binding, ULONG use, std::wstring package = L"Kerberos",
                Identity* identity = nullptr) {
        bindings_.application = binding;
        check(library_.acquire(nullptr, package.data(), use, nullptr, identity, nullptr, nullptr, &credentials_,
                               nullptr));
        open_ = true;
    }
    ~SspiContext() override {
        if (started_) library_.deleteContext(&context_);
        if (open_) library_.freeCredentials(&credentials_);
    }
    SspiContext(const SspiContext&) = delete;
    SspiContext& operator=(const SspiContext&) = delete;

    std::vector<std::uint8_t> next(std::span<const std::uint8_t> token) override {
        Buffer in[2];
        ULONG count = 0;
        if (bound_) in[count++] = {sizeof bindings_, kBindingsBuffer, &bindings_};
        if (!token.empty()) {
            in[count++] = {static_cast<ULONG>(token.size()), kTokenBuffer, const_cast<std::uint8_t*>(token.data())};
        }
        BufferList input{0, count, in};
        std::vector<std::uint8_t> answer(kMaxToken);
        Buffer out{static_cast<ULONG>(answer.size()), kTokenBuffer, answer.data()};
        BufferList output{0, 1, &out};
        const LONG status = step(started_ ? &context_ : nullptr, input, output);
        check(status);
        answer.resize(out.size);
        started_ = true;
        // Kerberos does not use the two values for a separate function at the end.
        if (status == kComplete || status == kCompleteContinue) check(-1);
        complete_ = status != kContinue;
        return answer;
    }

    std::vector<std::uint8_t> seal(std::span<const std::uint8_t> message) override {
        Sizes sizes;
        check(library_.queryContext(&context_, kSizes, &sizes));
        std::vector<std::uint8_t> out(sizes.trailer + message.size() + sizes.block);
        std::memcpy(out.data() + sizes.trailer, message.data(), message.size());
        const auto length = static_cast<ULONG>(message.size());
        Buffer parts[] = {{sizes.trailer, kTokenBuffer, out.data()},
                          {length, kDataBuffer, out.data() + sizes.trailer},
                          {sizes.block, kPaddingBuffer, out.data() + sizes.trailer + length}};
        BufferList list{0, 3, parts};
        check(library_.encrypt(&context_, 0, &list, 0));
        // The signature can be shorter than its space. The three parts must have no gap.
        std::memmove(out.data() + parts[0].size, parts[1].data, parts[1].size);
        std::memmove(out.data() + parts[0].size + parts[1].size, parts[2].data, parts[2].size);
        out.resize(parts[0].size + parts[1].size + parts[2].size);
        return out;
    }

    std::vector<std::uint8_t> unseal(std::span<const std::uint8_t> message) override {
        std::vector<std::uint8_t> copy(message.begin(), message.end());
        Buffer parts[] = {{static_cast<ULONG>(copy.size()), kStreamBuffer, copy.data()}, {0, kDataBuffer, nullptr}};
        BufferList list{0, 2, parts};
        ULONG quality = 0;
        constexpr ULONG kNotEncrypted = 0x80000001;
        if (library_.decrypt(&context_, &list, 0, &quality) < 0 || quality == kNotEncrypted) {
            throw EncryptionError("The signature of a message of the server is not correct.");
        }
        const auto* data = static_cast<const std::uint8_t*>(parts[1].data);
        return {data, data + parts[1].size};
    }

    KerberosUser user() const override {
        wchar_t* name = nullptr;
        check(library_.queryContext(&context_, kNames, &name));
        KerberosUser user{wideToUtf8(name), nullptr};
        library_.freeBuffer(name);
        HANDLE token = nullptr;
        check(library_.queryToken(&context_, &token));
        user.accessToken = std::shared_ptr<void>(token, [](void* handle) { CloseHandle(handle); });
        return user;
    }

protected:
    /**
     * Do one step of Windows.
     * @param context  The context, or null for the first step.
     * @param input    The token of the other side and the bindings.
     * @param output   Receives the token for the other side.
     */
    virtual LONG step(SspiHandle* context, BufferList& input, BufferList& output) = 0;

    /**
     * Change a failure to an exception.
     * @param status  The result of a function.
     */
    static void check(LONG status) {
        if (status >= 0) return;
        if (status == kWrongPassword) throw PasswordError();
        char text[40];
        std::snprintf(text, sizeof text, "Kerberos: error 0x%08lX", static_cast<unsigned long>(status));
        throw AuthenticationError(text);
    }

    const Library& library_ = Library::get();
    SspiHandle credentials_;
    bool bound_ = true;  ///< The token is only for one connection.
    mutable SspiHandle context_;

private:
    Bindings bindings_;
    bool open_ = false;
    bool started_ = false;
};

/** The client side, with the ticket of the signed-in user. */
class SspiClient : public SspiContext {
public:
    /**
     * Prepare the name of the service.
     * @param service   The service.
     * @param host      The name of the server.
     * @param binding   The binding.
     * @param package   The method.
     * @param identity  The account, or null for the account of this process.
     */
    SspiClient(const std::string& service, const std::string& host, const SignInBinding& binding,
               const wchar_t* package = L"Kerberos", Identity* identity = nullptr)
        : SspiContext(binding, kOutbound, package, identity), service_(utf8ToWide(service + "/" + host)) {}

protected:
    ULONG flags_ = kFlags | kClientIntegrity;

private:
    LONG step(SspiHandle* context, BufferList& input, BufferList& output) override {
        ULONG flags = 0;
        return library_.startContext(&credentials_, context, service_.data(), flags_, 0,
                                     kNativeData, &input, 0, &context_, &output, &flags, nullptr);
    }

    std::wstring service_;
};

/** A wide text that no one can read after its use. */
class SecretText {
public:
    /**
     * Keep a text.
     * @param text  The UTF-8 text.
     */
    explicit SecretText(const std::string& text) : text_(utf8ToWide(text)) {}
    ~SecretText() { SecureZeroMemory(text_.data(), text_.size() * sizeof(wchar_t)); }
    SecretText(const SecretText&) = delete;
    SecretText& operator=(const SecretText&) = delete;

    /** Get the text. */
    const std::wstring& get() const { return text_; }

private:
    std::wstring text_;
};

/** The values of SEC_WINNT_AUTH_IDENTITY_EXW for an account. */
struct Login {
    /**
     * Prepare the values.
     * @param account   The account.
     * @param packages  The methods that Windows can use, or null for all of them.
     */
    Login(const PasswordAccount& account, const wchar_t* packages)
        : user(utf8ToWide(account.user)), domain(utf8ToWide(account.domain)), password(account.password) {
        identity.user = user.c_str();
        identity.userLength = static_cast<ULONG>(user.size());
        identity.domain = domain.c_str();
        identity.domainLength = static_cast<ULONG>(domain.size());
        identity.password = password.get().c_str();
        identity.passwordLength = static_cast<ULONG>(password.get().size());
        identity.packages = packages;
        identity.packagesLength = packages != nullptr ? static_cast<ULONG>(std::wcslen(packages)) : 0;
    }

    std::wstring user;
    std::wstring domain;
    SecretText password;
    Identity identity;
};

/** The client side, with a password. */
class SspiPasswordClient final : public SspiClient {
public:
    /**
     * Prepare the sign-in.
     * @param service  The service.
     * @param host     The name of the server.
     * @param login    The account.
     */
    SspiPasswordClient(const std::string& service, const std::string& host, Login& login)
        : SspiClient(service, host, {}, L"Negotiate", &login.identity) {
        flags_ |= kConfidential;
        bound_ = false;
    }
};

/** The server side. */
class SspiServer final : public SspiContext {
public:
    /**
     * Get the account of the server.
     * @param binding  The binding.
     */
    explicit SspiServer(const SignInBinding& binding) : SspiContext(binding, kInbound) {}

private:
    LONG step(SspiHandle* context, BufferList& input, BufferList& output) override {
        // Without the flag ASC_REQ_ALLOW_MISSING_BINDINGS, Windows also
        // refuses a token that has no bindings.
        ULONG flags = 0;
        return library_.acceptContext(&credentials_, context, &input, kFlags | kServerIntegrity, kNativeData,
                                      &context_, &output, &flags, nullptr);
    }
};

/** Tell if this is Windows 7 or later. The versions before do not always examine the bindings. */
bool examinesBindings() {
    // This function came with Windows 7. The functions that tell the version
    // do not always give the correct one.
    return GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetActiveProcessorCount") != nullptr;
}

}  // namespace

std::unique_ptr<KerberosContext> openKerberosClient(const std::string& host, const SignInBinding& binding) {
    if (!Library::get()) return nullptr;
    return std::make_unique<SspiClient>(kKerberosService, host, binding);
}

std::unique_ptr<KerberosContext> openPasswordClient(const std::string& service, const std::string& host,
                                                    const PasswordAccount& account) {
    if (!Library::get() || Library::get().encrypt == nullptr) return nullptr;
    // The NTLM of Windows XP usually has only its weak version 1.
    const wchar_t* const packages = examinesBindings() ? nullptr : L"Kerberos";
    Login login(account, packages);
    return std::make_unique<SspiPasswordClient>(service, host, login);
}

std::unique_ptr<KerberosContext> openKerberosServer(const SignInBinding& binding) {
    if (!Library::get() || !examinesBindings()) return nullptr;
    return std::make_unique<SspiServer>(binding);
}

}  // namespace solidvnc::sso
