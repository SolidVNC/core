// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "security.h"

#include <algorithm>

#include "des.h"
#include "messages.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::rfb {
namespace {

/** None: the server does not ask for a password. */
class NoPassword final : public SecurityMethod {
public:
    using SecurityMethod::SecurityMethod;
    std::optional<SecurityInfo> info() const override {
        return SecurityInfo{"No password, no encryption"};
    }
    bool alwaysHasResult() const noexcept override { return false; }
    void signIn(SignIn&) override {}
};

/**
 * Get the credentials from the user.
 * @param session        The objects of the session.
 * @param needsUserName  True if the server wants a user name also.
 * @throws CancelledError  The user gave no credentials.
 */
Credentials askCredentials(const SignIn& session, bool needsUserName) {
    std::optional<Credentials> answer =
        session.listener.onCredentials({session.security, needsUserName});
    if (!answer) throw CancelledError("The user gave no password.");
    return std::move(*answer);
}

/** VNC Authentication: a DES challenge with a password of 8 bytes. */
class VncPassword final : public SecurityMethod {
public:
    using SecurityMethod::SecurityMethod;
    std::optional<SecurityInfo> info() const override {
        return SecurityInfo{"VNC password, no encryption", 0, true};
    }

    void signIn(SignIn& session) override {
        std::array<std::uint8_t, 16> challenge{};
        session.connection.reader().read(challenge);
        Credentials credentials = askCredentials(session, false);
        answerVncChallenge(credentials.password, challenge);
        wipe(credentials.password);
        session.connection.send(ByteWriter().bytes(challenge));
    }
};

/** Plain: the user name and the password, for use in an encrypted connection only. */
class PlainPassword final : public SecurityMethod {
public:
    using SecurityMethod::SecurityMethod;
    std::optional<SecurityInfo> info() const override { return std::nullopt; }

    void signIn(SignIn& session) override {
        Credentials credentials = askCredentials(session, true);
        ByteWriter message;
        message.u32(static_cast<std::uint32_t>(credentials.userName.size()));
        message.u32(static_cast<std::uint32_t>(credentials.password.size()));
        message.text(credentials.userName).text(credentials.password);
        wipe(credentials.password);
        session.connection.send(message);
        message.wipe();
    }
};

/**
 * VeNCrypt: a TLS connection, and then one of the methods above.
 *
 * The server gives a list of subtypes. The X509 subtypes have a certificate,
 * thus the user can know the server. The TLS subtypes have none. They protect
 * the data only against a person who reads it, and not against a person who
 * changes it.
 */
class VeNCrypt final : public SecurityMethod {
public:
    using SecurityMethod::SecurityMethod;
    std::optional<SecurityInfo> info() const override { return std::nullopt; }

    void signIn(SignIn& session) override {
        ByteReader& reader = session.connection.reader();
        const int major = reader.u8();
        const int minor = reader.u8();
        if (major == 0 && minor < 2) {
            throw UnsupportedError("The encryption of the VNC server is too old.");
        }
        session.connection.send(ByteWriter().u8(0).u8(2));
        if (reader.u8() != 0) throw EncryptionError("The server refused VeNCrypt.");

        const Subtype& subtype = select(reader, session.options);
        session.connection.send(ByteWriter().u32(subtype.number));
        if (reader.u8() != 1) throw EncryptionError("The server refused the encryption method.");
        startTls(session, subtype.anonymous);
        subtype.method->signIn(session);
    }

private:
    /** One subtype of the protocol. */
    struct Subtype {
        std::uint32_t number;
        bool anonymous;
        std::unique_ptr<SecurityMethod> method;
    };

    /**
     * Read the subtypes of the server and select one.
     * @param reader   The data from the server.
     * @param options  The settings.
     */
    const Subtype& select(ByteReader& reader, const ClientOptions& options) const {
        std::vector<std::uint32_t> offered(reader.u8());
        for (std::uint32_t& number : offered) number = reader.u32();
        // A certificate is better than no certificate. Then use the sequence
        // of the server, which knows its passwords.
        for (const bool anonymous : {false, true}) {
            if (anonymous && options.requireIdentity()) break;
            for (const std::uint32_t number : offered) {
                for (const Subtype& subtype : subtypes_) {
                    if (subtype.number == number && subtype.anonymous == anonymous) return subtype;
                }
            }
        }
        throw UnsupportedError("The server has no encryption method that the settings permit.");
    }

    /**
     * Start the encryption, and ask the user to accept the server.
     * @param session    The objects of the session.
     * @param anonymous  True for a subtype without a certificate.
     */
    static void startTls(SignIn& session, bool anonymous) {
        // The server waits for the client now. Thus there must be no more data.
        if (session.connection.reader().buffered() != 0) {
            throw ProtocolError("The server sent data before the encryption started.");
        }
        auto stream = tls::TlsStream::connect(session.connection.network(),
                                              {std::max(session.options.minimumKeyBits, 128),
                                               anonymous});
        const std::optional<ServerIdentity> identity = stream->identity();
        session.security = {stream->description(), stream->keyBits(), false,
                            identity.has_value()};
        session.connection.protect(std::move(stream));
        approve(session);
        if (identity && !session.listener.onIdentity(*identity)) {
            throw CancelledError("The user did not accept the identity of the server.");
        }
    }

    const Subtype subtypes_[6] = {
        {kTlsNone, true, std::make_unique<NoPassword>(kNoneType)},
        {kTlsVnc, true, std::make_unique<VncPassword>(kVncPasswordType)},
        {kTlsPlain, true, std::make_unique<PlainPassword>(kPlainType)},
        {kX509None, false, std::make_unique<NoPassword>(kNoneType)},
        {kX509Vnc, false, std::make_unique<VncPassword>(kVncPasswordType)},
        {kX509Plain, false, std::make_unique<PlainPassword>(kPlainType)},
    };
};

/**
 * Change the sequence of the bits in a byte.
 * @param byte  The byte.
 */
std::uint8_t reverseBits(std::uint8_t byte) {
    unsigned result = 0;
    for (int bit = 0; bit < 8; ++bit) result |= (byte >> bit & 1U) << (7 - bit);
    return static_cast<std::uint8_t>(result);
}

}  // namespace

void answerVncChallenge(std::string_view password, std::span<std::uint8_t, 16> challenge) {
    std::array<std::uint8_t, 8> key{};
    for (std::size_t i = 0; i < std::min(password.size(), key.size()); ++i) {
        // VNC programs use each byte of the key with its bits reversed.
        key[i] = reverseBits(static_cast<std::uint8_t>(password[i]));
    }
    const Des des(key);
    des.encrypt(challenge.first<8>());
    des.encrypt(challenge.last<8>());
    for (volatile std::uint8_t& byte : key) byte = 0;
}

void approve(const SignIn& session) {
    if (session.security.encryptionBits < session.options.minimumKeyBits) {
        throw EncryptionError("The settings do not permit an encryption key of this size.");
    }
    if (!session.listener.onSecurity(session.security)) {
        throw CancelledError("The user did not accept the security of the connection.");
    }
}

SecurityMethods makeSecurityMethods() {
    SecurityMethods list;
    list.push_back(std::make_unique<VeNCrypt>(kVeNCryptType));
    list.push_back(std::make_unique<NoPassword>(kNoneType));
    list.push_back(std::make_unique<VncPassword>(kVncPasswordType));
    return list;
}

}  // namespace solidvnc::rfb
