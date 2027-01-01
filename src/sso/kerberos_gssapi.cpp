// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Kerberos with the GSSAPI library of the system. The program loads it at the
// first use, because not all computers have it. The types are those of RFC 2744.
#include <dlfcn.h>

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
constexpr std::uint32_t kIntegrity = 32;
constexpr std::uint32_t kAnonymous = 64;
constexpr std::uint32_t kChannelBound = 2048;  ///< The client also used the bindings. From MIT Kerberos 1.19.

constexpr int kMechanismCode = 2;

char kerberosBytes[] = "\x2A\x86\x48\x86\xF7\x12\x01\x02\x02";
char hostServiceBytes[] = "\x2A\x86\x48\x86\xF7\x12\x01\x02\x01\x04";
Oid kerberosOid{9, kerberosBytes};         ///< 1.2.840.113554.1.2.2
Oid hostServiceOid{10, hostServiceBytes};  ///< 1.2.840.113554.1.2.1.4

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
                    load(startContext, "gss_init_sec_context") && load(acceptContext, "gss_accept_sec_context");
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
};

/**
 * Tell if a mechanism is Kerberos.
 * @param mechanism  The mechanism, or null.
 */
bool isKerberos(const Oid* mechanism) {
    return mechanism != nullptr && mechanism->length == kerberosOid.length &&
           std::memcmp(mechanism->elements, kerberosOid.elements, kerberosOid.length) == 0;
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
        const auto* bytes = static_cast<const std::uint8_t*>(output.value);
        return {bytes, bytes + output.length};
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

/** The client side. */
class GssClient final : public GssContext {
public:
    /**
     * Find the name of the service.
     * @param host     The name of the server.
     * @param binding  The binding.
     */
    GssClient(const std::string& host, const SignInBinding& binding) : GssContext(binding) {
        std::string service = std::string(kKerberosService) + "@" + host;
        Buffer text{service.size(), service.data()};
        Status minor = 0;
        check(library_.importName(&minor, &text, &hostServiceOid, &name_), minor);
    }

private:
    Status step(Status& minor, Buffer& input, Buffer& output) override {
        return library_.startContext(&minor, nullptr, &context_, name_, &kerberosOid,
                                     kMutual | kReplay | kSequence | kIntegrity, 0, &bindings_, &input, nullptr,
                                     &output, nullptr, nullptr);
    }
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
    return std::make_unique<GssClient>(host, binding);
}

std::unique_ptr<KerberosContext> openKerberosServer(const SignInBinding& binding) {
    if (!Library::get()) return nullptr;
    return std::make_unique<GssServer>(binding);
}

}  // namespace solidvnc::sso
