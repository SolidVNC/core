// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Kerberos with the GSSAPI library of the system. The program loads it at the
// first use, because not all computers have it. The types are those of RFC 2744.
#include <dlfcn.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string_view>

#include "kerberos_context.h"

namespace solidvnc::sso {
namespace {

// On the Mac with an Intel processor, the structures have this old alignment.
#if defined(__APPLE__) && (defined(__i386__) || defined(__x86_64__))
#pragma pack(push, 2)
#endif
/** gss_OID_desc */
struct Oid {
    std::uint32_t length;
    void* elements;
};
/** gss_OID_set_desc */
struct OidSet {
    std::size_t count;
    Oid* elements;
};
/** gss_buffer_desc */
struct Buffer {
    std::size_t length = 0;
    void* value = nullptr;
};
/** gss_channel_bindings_struct */
struct Bindings {
    std::uint32_t initiatorType = 0;
    Buffer initiator;
    std::uint32_t acceptorType = 0;
    Buffer acceptor;
    Buffer applicationData;
};
#if defined(__APPLE__) && (defined(__i386__) || defined(__x86_64__))
#pragma pack(pop)
#endif

using Status = std::uint32_t;
using Context = struct ContextData*;
using Name = struct NameData*;
using Credential = struct CredentialData*;

constexpr Status kErrorMask = 0xFFFF0000;
constexpr Status kContinue = 1;

constexpr std::uint32_t kMutual = 2;
constexpr std::uint32_t kReplay = 4;
constexpr std::uint32_t kSequence = 8;
constexpr std::uint32_t kConfidential = 16;
constexpr std::uint32_t kIntegrity = 32;
constexpr std::uint32_t kAnonymous = 64;
constexpr std::uint32_t kChannelBound = 2048;  ///< The client also used the bindings. From MIT Kerberos 1.19.

constexpr int kMechanismCode = 2;
constexpr int kInitiate = 1;
constexpr std::uint32_t kAllTime = 0xFFFFFFFF;

// The errors of Kerberos for a password that is not correct.
constexpr Status kWrongPassword = static_cast<Status>(-1765328360);  ///< KRB5KDC_ERR_PREAUTH_FAILED
constexpr Status kWrongKey = static_cast<Status>(-1765328353);       ///< KRB5KRB_AP_ERR_BAD_INTEGRITY

char kerberosBytes[] = "\x2A\x86\x48\x86\xF7\x12\x01\x02\x02";
char hostServiceBytes[] = "\x2A\x86\x48\x86\xF7\x12\x01\x02\x01\x04";
char negotiateBytes[] = "\x2B\x06\x01\x05\x05\x02";
char userNameBytes[] = "\x2A\x86\x48\x86\xF7\x12\x01\x02\x01\x01";
Oid kerberosOid{9, kerberosBytes};         ///< 1.2.840.113554.1.2.2
Oid hostServiceOid{10, hostServiceBytes};  ///< 1.2.840.113554.1.2.1.4
Oid negotiateOid{6, negotiateBytes};       ///< 1.3.6.1.5.5.2, a method around the other ones
Oid userNameOid{10, userNameBytes};        ///< 1.2.840.113554.1.2.1.1

/** The functions of the library. */
class Library {
public:
    /** Get the library. Its functions are null if the computer has none. */
    static const Library& get() {
        static const Library library;
        return library;
    }

    explicit operator bool() const noexcept { return complete_; }

    Status (*importName)(Status*, Buffer*, Oid*, Name*) = nullptr;
    Status (*displayName)(Status*, Name, Buffer*, Oid**) = nullptr;
    Status (*displayStatus)(Status*, Status, int, Oid*, Status*, Buffer*) = nullptr;
    Status (*releaseName)(Status*, Name*) = nullptr;
    Status (*releaseBuffer)(Status*, Buffer*) = nullptr;
    Status (*deleteContext)(Status*, Context*, Buffer*) = nullptr;
    Status (*startContext)(Status*, Credential, Context*, Name, Oid*, std::uint32_t, std::uint32_t, Bindings*,
                           Buffer*, Oid**, Buffer*, std::uint32_t*, std::uint32_t*) = nullptr;
    Status (*acceptContext)(Status*, Context*, Credential, Buffer*, Bindings*, Name*, Oid**, Buffer*,
                            std::uint32_t*, std::uint32_t*, Credential*) = nullptr;
    Status (*wrap)(Status*, Context, int, std::uint32_t, Buffer*, int*, Buffer*) = nullptr;
    Status (*unwrap)(Status*, Context, Buffer*, Buffer*, int*, std::uint32_t*) = nullptr;
    Status (*releaseCredential)(Status*, Credential*) = nullptr;

    /** Null if the library does not have this function, for example on the Mac. */
    Status (*useLogin)(Status*, Name, Buffer*, std::uint32_t, OidSet*, int, Credential*, OidSet**,
                       std::uint32_t*) = nullptr;

private:
    Library() {
        constexpr const char* kFiles[] = {
#ifdef __APPLE__
            "/System/Library/Frameworks/GSS.framework/GSS",
#else
            "libgssapi_krb5.so.2", "libgssapi.so.3", "libgssapi.so.10",
#endif
        };
        for (const char* file : kFiles) {
            handle_ = dlopen(file, RTLD_NOW | RTLD_LOCAL);
            if (handle_ != nullptr) break;
        }
        if (handle_ == nullptr) return;
        complete_ = load(importName, "gss_import_name") && load(displayName, "gss_display_name") &&
                    load(displayStatus, "gss_display_status") && load(releaseName, "gss_release_name") &&
                    load(releaseBuffer, "gss_release_buffer") &&
                    load(deleteContext, "gss_delete_sec_context") &&
                    load(startContext, "gss_init_sec_context") && load(acceptContext, "gss_accept_sec_context") &&
                    load(wrap, "gss_wrap") && load(unwrap, "gss_unwrap") &&
                    load(releaseCredential, "gss_release_cred");
#ifndef __APPLE__
        load(useLogin, "gss_acquire_cred_with_password");
#endif
    }

    /**
     * Find a function.
     * @param function  Receives the address.
     * @param name      The name.
     * @return False if the library does not have it.
     */
    template <class Function>
    bool load(Function& function, const char* name) {
        function = reinterpret_cast<Function>(dlsym(handle_, name));
        return function != nullptr;
    }

    void* handle_ = nullptr;  ///< It stays open, because Kerberos can have its own threads.
    bool complete_ = false;
};

/** A buffer that the library made. */
class OwnedBuffer : public Buffer {
public:
    OwnedBuffer() = default;
    ~OwnedBuffer() {
        Status minor = 0;
        Library::get().releaseBuffer(&minor, this);
    }
    OwnedBuffer(const OwnedBuffer&) = delete;
    OwnedBuffer& operator=(const OwnedBuffer&) = delete;

    /** Get the contents as text. */
    std::string_view text() const { return {static_cast<const char*>(value), length}; }

    /** Get a copy of the contents. */
    std::vector<std::uint8_t> bytes() const {
        const auto* start = static_cast<const std::uint8_t*>(value);
        return {start, start + length};
    }
};

/**
 * Tell if a mechanism is Kerberos.
 * @param mechanism  The mechanism, or null.
 */
bool isKerberos(const Oid* mechanism) {
    return mechanism != nullptr && mechanism->length == kerberosOid.length &&
           std::memcmp(mechanism->elements, kerberosOid.elements, kerberosOid.length) == 0;
}

/**
 * Move the end of an encrypted message to its start, as Windows does. Some
 * servers do not read a message with a different order. RFC 4121 (4.2.5) lets
 * the sender select the order.
 * @param message  The message of gss_wrap().
 */
std::vector<std::uint8_t> moveTrailer(std::vector<std::uint8_t> message) {
    constexpr std::size_t kHeader = 16;
    constexpr std::size_t kTrailer = 28;  ///< The copy of the header, and the signature.
    constexpr std::size_t kRotation = 6;  ///< The position of the 16-bit rotation in the header.
    const bool isNewFormat = message.size() >= kHeader + kTrailer && message[0] == 5 && message[1] == 4;
    if (isNewFormat && message[kRotation] == 0 && message[kRotation + 1] == 0) {
        message[kRotation + 1] = kTrailer;
        std::rotate(message.begin() + kHeader, message.end() - kTrailer, message.end());
    }
    return message;
}

/** The part that the two sides share. */
class GssContext : public KerberosContext {
public:
    /**
     * Keep the binding.
     * @param binding  The binding.
     */
    explicit GssContext(const SignInBinding& binding) : binding_(binding) {
        bindings_.applicationData = {binding_.size(), binding_.data()};
    }
    ~GssContext() override {
        Status minor = 0;
        if (context_ != nullptr) library_.deleteContext(&minor, &context_, nullptr);
        if (name_ != nullptr) library_.releaseName(&minor, &name_);
    }
    GssContext(const GssContext&) = delete;
    GssContext& operator=(const GssContext&) = delete;

    std::vector<std::uint8_t> next(std::span<const std::uint8_t> token) override {
        Buffer input{token.size(), const_cast<std::uint8_t*>(token.data())};
        OwnedBuffer output;
        Status minor = 0;
        const Status major = step(minor, input, output);
        check(major, minor);
        complete_ = (major & kContinue) == 0;
        if (complete_) finish();
        return output.bytes();
    }

    std::vector<std::uint8_t> seal(std::span<const std::uint8_t> message) override {
        Buffer input{message.size(), const_cast<std::uint8_t*>(message.data())};
        OwnedBuffer output;
        Status minor = 0;
        int confidential = 0;
        check(library_.wrap(&minor, context_, 1, 0, &input, &confidential, &output), minor);
        if (confidential == 0) throw EncryptionError("Kerberos cannot encrypt the message.");
        return moveTrailer(output.bytes());
    }

    std::vector<std::uint8_t> unseal(std::span<const std::uint8_t> message) override {
        Buffer input{message.size(), const_cast<std::uint8_t*>(message.data())};
        OwnedBuffer output;
        Status minor = 0;
        int confidential = 0;
        const Status major = library_.unwrap(&minor, context_, &input, &output, &confidential, nullptr);
        if ((major & kErrorMask) != 0 || confidential == 0) {
            throw EncryptionError("The signature of a message of the server is not correct.");
        }
        return output.bytes();
    }

    KerberosUser user() const override {
        OwnedBuffer text;
        Status minor = 0;
        check(library_.displayName(&minor, name_, &text, nullptr), minor);
        return {std::string(text.text()), nullptr};
    }

protected:
    /**
     * Do one step of the library.
     * @param minor   Receives the error number of Kerberos.
     * @param input   The token of the other side.
     * @param output  Receives the token for the other side.
     */
    virtual Status step(Status& minor, Buffer& input, Buffer& output) = 0;

    /** Examine the result at the end. */
    virtual void finish() {}

    /**
     * Change a failure to an exception.
     * @param major  The result of a function.
     * @param minor  The error number of Kerberos.
     */
    void check(Status major, Status minor) const {
        if ((major & kErrorMask) == 0) return;
        if (minor == kWrongPassword || minor == kWrongKey) throw PasswordError();
        OwnedBuffer text;
        Status ignored = 0;
        Status more = 0;
        library_.displayStatus(&ignored, minor, kMechanismCode, &kerberosOid, &more, &text);
        throw AuthenticationError("Kerberos: " + std::string(text.text()) + " (" + std::to_string(major >> 16) +
                                  ")");
    }

    const Library& library_ = Library::get();
    Context context_ = nullptr;
    Name name_ = nullptr;  ///< The server on the client side, and the user on the server side.
    Bindings bindings_;

private:
    SignInBinding binding_;
};

/** The client side, with the ticket of the signed-in user. */
class GssClient : public GssContext {
public:
    /**
     * Find the name of the service.
     * @param service  The service.
     * @param host     The name of the server.
     * @param binding  The binding.
     */
    GssClient(const std::string& service, const std::string& host, const SignInBinding& binding)
        : GssContext(binding) {
        name_ = importName(service + "@" + host, hostServiceOid);
    }

protected:
    /**
     * Make a name of the library. The caller must release it.
     * @param text  The text.
     * @param type  The type of the name.
     */
    Name importName(std::string text, Oid& type) {
        Buffer buffer{text.size(), text.data()};
        Name name = nullptr;
        Status minor = 0;
        check(library_.importName(&minor, &buffer, &type, &name), minor);
        return name;
    }

private:
    Status step(Status& minor, Buffer& input, Buffer& output) override {
        return library_.startContext(&minor, nullptr, &context_, name_, &kerberosOid,
                                     kMutual | kReplay | kSequence | kIntegrity, 0, &bindings_, &input, nullptr,
                                     &output, nullptr, nullptr);
    }
};

/** The client side, with a password. */
class GssPasswordClient final : public GssClient {
public:
    /**
     * Get a ticket of the user.
     * @param service  The service.
     * @param host     The name of the server.
     * @param account  The account.
     */
    GssPasswordClient(const std::string& service, const std::string& host, const PasswordAccount& account)
        : GssClient(service, host, {}) {
        std::string principal = account.user;
        if (!account.domain.empty()) {
            // The realm of a Windows domain is its name with capital letters.
            principal += '@';
            for (const char c : account.domain) principal += c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c;
        }
        Name user = importName(std::move(principal), userNameOid);
        Buffer password{account.password.size(), const_cast<char*>(account.password.data())};
        OidSet methods{1, &negotiateOid};
        Status minor = 0;
        Status ignored = 0;
        const Status major = library_.useLogin(&minor, user, &password, kAllTime, &methods, kInitiate,
                                               &credential_, nullptr, nullptr);
        library_.releaseName(&ignored, &user);
        check(major, minor);
    }
    ~GssPasswordClient() override {
        Status minor = 0;
        if (credential_ != nullptr) library_.releaseCredential(&minor, &credential_);
    }

private:
    Status step(Status& minor, Buffer& input, Buffer& output) override {
        return library_.startContext(&minor, credential_, &context_, name_, &negotiateOid,
                                     kMutual | kReplay | kSequence | kConfidential | kIntegrity, 0, nullptr,
                                     &input, nullptr, &output, nullptr, nullptr);
    }

    Credential credential_ = nullptr;
};

/** The server side. */
class GssServer final : public GssContext {
public:
    using GssContext::GssContext;

private:
    Status step(Status& minor, Buffer& input, Buffer& output) override {
        return library_.acceptContext(&minor, &context_, nullptr, &input, &bindings_, &name_, &mechanism_, &output,
                                      &flags_, nullptr, nullptr);
    }

    void finish() override {
        // The library can have more mechanisms, for example NTLM.
        if (!isKerberos(mechanism_)) throw AuthenticationError("The token is not for Kerberos.");
        if ((flags_ & kAnonymous) != 0) throw AuthenticationError("The Kerberos ticket has no user.");
        if ((flags_ & kChannelBound) == 0) {
            throw AuthenticationError(
                "The Kerberos token is not for this connection, or the Kerberos library of the server is too old.");
        }
    }

    Oid* mechanism_ = nullptr;
    std::uint32_t flags_ = 0;
};

}  // namespace

std::unique_ptr<KerberosContext> openKerberosClient(const std::string& host, const SignInBinding& binding) {
    if (!Library::get()) return nullptr;
    return std::make_unique<GssClient>(kKerberosService, host, binding);
}

std::unique_ptr<KerberosContext> openPasswordClient(const std::string& service, const std::string& host,
                                                    const PasswordAccount& account) {
    if (!Library::get() || Library::get().useLogin == nullptr) return nullptr;
    return std::make_unique<GssPasswordClient>(service, host, account);
}

std::unique_ptr<KerberosContext> openKerberosServer(const SignInBinding& binding) {
    if (!Library::get()) return nullptr;
    return std::make_unique<GssServer>(binding);
}

}  // namespace solidvnc::sso
