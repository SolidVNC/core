// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "solidvnc/base/identity.h"
#include "solidvnc/base/sign_in.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::tls {

/**
 * Fill a buffer with secure random numbers.
 * @param out  The destination.
 * @throws EncryptionError  The system has no source of secure random numbers.
 */
void randomBytes(std::span<std::uint8_t> out);

/**
 * Get the identity from the certificate of a server. Use this function for
 * a connection that a different library encrypts.
 * @param certificate  The certificate as PEM text. The function uses only the first one.
 * @throws EncryptionError  The text is not a certificate.
 */
ServerIdentity identityFromPem(const std::string& certificate);

/**
 * Get the identity from the certificate of a server.
 * @param certificate  The certificate (DER).
 */
ServerIdentity identityFromDer(std::span<const std::uint8_t> certificate);

/**
 * Calculate the value that connects a token to one connection with one server.
 * @param fingerprint  The fingerprint of the server, as in ServerIdentity.
 * @param random       The random number that the server made for this connection.
 */
SignInBinding signInBinding(const std::string& fingerprint, std::span<const std::uint8_t, 32> random);

/** The certificate of a server, and its private key. */
class Credentials {
public:
    /**
     * Make a new key, and a certificate that the key signs itself.
     * @param name  The name of the computer, for the certificate.
     */
    static Credentials generate(std::string_view name);

    /**
     * Read a certificate and a key.
     * @param certificate  The certificate as PEM text. More certificates of the chain can follow.
     * @param key          The private key as PEM text, without a password.
     * @throws EncryptionError  The text is not correct, or the key is for a different certificate.
     */
    static Credentials fromPem(const std::string& certificate, const std::string& key);

    Credentials(Credentials&&) noexcept;
    Credentials& operator=(Credentials&&) noexcept;
    ~Credentials();

    /** Get the certificate as PEM text. */
    std::string certificatePem() const;

    /** Get the private key as PEM text. Keep this text secret. */
    std::string keyPem() const;

    /** Get the identity that a client sees. */
    ServerIdentity identity() const;

private:
    friend class TlsStream;
    struct Data;
    explicit Credentials(std::shared_ptr<Data> data) : data_(std::move(data)) {}

    std::shared_ptr<Data> data_;  ///< A connection also keeps this data.
};

/** The settings of the client side. */
struct ClientSettings {
    /** The smallest key size to accept: 128 or 256 bits. */
    int minimumKeyBits = 128;

    /**
     * True to use a connection without a certificate. The data is encrypted,
     * but the client cannot know which computer is at the other end.
     */
    bool anonymous = false;

    /**
     * True to also offer the CBC ciphers of TLS 1.2, as the last choice. A
     * Windows computer before Windows 10 has no better ones. The client does
     * not use this value together with anonymous.
     */
    bool oldCiphers = false;
};

/** The settings of the server side. */
struct ServerSettings {
    /** The smallest key size to accept: 128 or 256 bits. */
    int minimumKeyBits = 128;
};

/**
 * An encrypted connection. It sends its data through a different stream.
 *
 * The client does not examine who signed the certificate, because most VNC
 * servers sign their own. The caller must examine identity() before it
 * sends secret data.
 */
class TlsStream final : public Stream {
public:
    /**
     * Start the encryption as a client. The function waits for the server.
     * @param inner     The connection. It must exist longer than the new stream.
     * @param settings  The settings.
     * @throws EncryptionError  The two computers cannot make a secure connection.
     */
    static std::unique_ptr<TlsStream> connect(Stream& inner, const ClientSettings& settings);

    /**
     * Start the encryption as a server. The function waits for the client.
     * @param inner        The connection. It must exist longer than the new stream.
     * @param credentials  The certificate and the key.
     * @param settings     The settings.
     * @throws EncryptionError  The two computers cannot make a secure connection.
     */
    static std::unique_ptr<TlsStream> accept(Stream& inner, const Credentials& credentials,
                                             const ServerSettings& settings = {});

    ~TlsStream() override;

    std::size_t readSome(std::span<std::uint8_t> out) override;
    void write(std::span<const std::uint8_t> data) override;
    void shutdown() noexcept override;

    /** Get the size of the encryption key, in bits. */
    int keyBits() const;

    /** Get the protocol and the cipher, for a person. */
    std::string description() const;

    /** Get the identity of the server. There is none for an anonymous connection. */
    std::optional<ServerIdentity> identity() const;

    /**
     * Get the public key of the server, as the SubjectPublicKeyInfo (DER) of
     * its certificate. It is empty for an anonymous connection.
     */
    std::vector<std::uint8_t> publicKey() const;

private:
    struct Engine;
    explicit TlsStream(std::unique_ptr<Engine> engine);

    std::unique_ptr<Engine> engine_;
};

}  // namespace solidvnc::tls
