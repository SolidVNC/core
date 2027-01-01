// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Kerberos with SSPI, from Windows 2000. Windows 95 and NT 4.0 do not have it,
// thus the program loads the functions at the first use.
#include <windows.h>

#include <array>
#include <cstdio>
#include <cstring>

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

constexpr ULONG kTokenBuffer = 2;
constexpr ULONG kBindingsBuffer = 14;

constexpr ULONG kOutbound = 2;
constexpr ULONG kInbound = 1;
constexpr ULONG kNativeData = 16;  ///< SECURITY_NATIVE_DREP
constexpr ULONG kNames = 1;        ///< SECPKG_ATTR_NAMES

// The client and the server have the same numbers, but not for the integrity.
constexpr ULONG kMutual = 0x2;
constexpr ULONG kReplay = 0x4;
constexpr ULONG kSequence = 0x8;
constexpr ULONG kClientIntegrity = 0x10000;
constexpr ULONG kServerIntegrity = 0x20000;
constexpr ULONG kFlags = kMutual | kReplay | kSequence;

constexpr LONG kContinue = 0x00090312;        ///< SEC_I_CONTINUE_NEEDED
constexpr LONG kComplete = 0x00090313;        ///< SEC_I_COMPLETE_NEEDED
constexpr LONG kCompleteContinue = 0x00090314;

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

private:
    Library() {
        library_ = LoadLibraryA("secur32.dll");
        if (library_ == nullptr) return;
        complete_ = load(acquire, "AcquireCredentialsHandleW") && load(freeCredentials, "FreeCredentialsHandle") &&
                    load(startContext, "InitializeSecurityContextW") &&
                    load(acceptContext, "AcceptSecurityContext") && load(deleteContext, "DeleteSecurityContext") &&
                    load(queryContext, "QueryContextAttributesW") &&
                    load(queryToken, "QuerySecurityContextToken") && load(freeBuffer, "FreeContextBuffer");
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
     * Get the account of this process.
     * @param binding  The binding.
     * @param use      kOutbound for the client, or kInbound for the server.
     */
    SspiContext(const SignInBinding& binding, ULONG use) {
        bindings_.application = binding;
        wchar_t package[] = L"Kerberos";
        check(library_.acquire(nullptr, package, use, nullptr, nullptr, nullptr, nullptr, &credentials_, nullptr));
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
        in[count++] = {sizeof bindings_, kBindingsBuffer, &bindings_};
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
        char text[40];
        std::snprintf(text, sizeof text, "Kerberos: error 0x%08lX", static_cast<unsigned long>(status));
        throw AuthenticationError(text);
    }

    const Library& library_ = Library::get();
    SspiHandle credentials_;
    mutable SspiHandle context_;

private:
    Bindings bindings_;
    bool open_ = false;
    bool started_ = false;
};

/** The client side. */
class SspiClient final : public SspiContext {
public:
    /**
     * Prepare the name of the service.
     * @param host     The name of the server.
     * @param binding  The binding.
     */
    SspiClient(const std::string& host, const SignInBinding& binding)
        : SspiContext(binding, kOutbound), service_(utf8ToWide(std::string(kKerberosService) + "/" + host)) {}

private:
    LONG step(SspiHandle* context, BufferList& input, BufferList& output) override {
        ULONG flags = 0;
        return library_.startContext(&credentials_, context, service_.data(), kFlags | kClientIntegrity, 0,
                                     kNativeData, &input, 0, &context_, &output, &flags, nullptr);
    }

    std::wstring service_;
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
    OSVERSIONINFOA version{};
    version.dwOSVersionInfoSize = sizeof version;
#ifdef _MSC_VER
#pragma warning(suppress : 4996)
#endif
    if (!GetVersionExA(&version)) return false;
    return version.dwMajorVersion > 6 || (version.dwMajorVersion == 6 && version.dwMinorVersion >= 1);
}

}  // namespace

std::unique_ptr<KerberosContext> openKerberosClient(const std::string& host, const SignInBinding& binding) {
    if (!Library::get()) return nullptr;
    return std::make_unique<SspiClient>(host, binding);
}

std::unique_ptr<KerberosContext> openKerberosServer(const SignInBinding& binding) {
    if (!Library::get() || !examinesBindings()) return nullptr;
    return std::make_unique<SspiServer>(binding);
}

}  // namespace solidvnc::sso
