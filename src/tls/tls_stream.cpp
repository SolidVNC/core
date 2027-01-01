#include <cstdlib>
// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/tls/tls_stream.h"

#include <mbedtls/pem.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <mutex>
#include <vector>

#include "crypto.h"
#include "solidvnc/base/error.h"

namespace solidvnc::tls {
namespace {

// ECDH without a certificate. cmake/mbedtls-changes.cmake adds this suite.
constexpr int kAnonymousSuite = 0xC019;
constexpr std::size_t kReadSize = 16 * 1024;

// Processors with AES instructions are fastest with AES. ChaCha20 also has a
// 256-bit key, and it is 3 times faster on processors without these
// instructions. docs/benchmarks.md has the values.
#if defined(MBEDTLS_AESNI_C) || defined(MBEDTLS_AESCE_C)
constexpr bool kFastAes = true;
#else
constexpr bool kFastAes = false;
#endif

/** The cipher suites with a 256-bit key and AES. */
constexpr int kAes256[] = {MBEDTLS_TLS1_3_AES_256_GCM_SHA384,
                           MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,
                           MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384};
/** The cipher suites with a 256-bit key and ChaCha20. */
constexpr int kChaCha20[] = {MBEDTLS_TLS1_3_CHACHA20_POLY1305_SHA256,
                             MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
                             MBEDTLS_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256};
/** The cipher suites with a 128-bit key. */
constexpr int kAes128[] = {MBEDTLS_TLS1_3_AES_128_GCM_SHA256,
                           MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
                           MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256};
/** The old cipher suites with a 256-bit key. */
constexpr int kOldAes256[] = {MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA384,
                              MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA};
/** The old cipher suites with a 128-bit key. */
constexpr int kOldAes128[] = {MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA256,
                              MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA};

/**
 * Make the list of cipher suites, with the best one first.
 * @param minimumKeyBits  The smallest key size.
 * @param old             True to add the CBC ciphers.
 */
std::vector<int> selectSuites(int minimumKeyBits, bool old = false) {
    std::vector<int> list;
    const auto add = [&](const auto& suites) {
        for (const int suite : suites) list.push_back(suite);
    };
    if (!kFastAes) add(kChaCha20);
    add(kAes256);
    if (kFastAes) add(kChaCha20);
    if (minimumKeyBits <= 128) add(kAes128);
    if (old) add(kOldAes256);
    if (old && minimumKeyBits <= 128) add(kOldAes128);
    return list;
}

/**
 * Owns an object of Mbed TLS.
 * @tparam Object  The type.
 * @tparam Init    The function that prepares the object.
 * @tparam Free    The function that releases its memory.
 */
template <class Object, void (*Init)(Object*), void (*Free)(Object*)>
class Owned {
public:
    Owned() { Init(&object_); }
    ~Owned() { Free(&object_); }
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;

    /** Get the object for a call to Mbed TLS. */
    Object* get() { return &object_; }

    /** Get a member of the object. */
    Object* operator->() { return &object_; }

private:
    Object object_;
};

using Key = Owned<mbedtls_pk_context, mbedtls_pk_init, mbedtls_pk_free>;
using Pem = Owned<mbedtls_pem_context, mbedtls_pem_init, mbedtls_pem_free>;
using Certificate = Owned<mbedtls_x509_crt, mbedtls_x509_crt_init, mbedtls_x509_crt_free>;
using CertificateWriter = Owned<mbedtls_x509write_cert, mbedtls_x509write_crt_init,
                                mbedtls_x509write_crt_free>;
using Config = Owned<mbedtls_ssl_config, mbedtls_ssl_config_init, mbedtls_ssl_config_free>;
using Context = Owned<mbedtls_ssl_context, mbedtls_ssl_init, mbedtls_ssl_free>;

/**
 * Get the common name of a certificate.
 * @param certificate  The certificate.
 */
std::string commonName(const mbedtls_x509_crt& certificate) {
    constexpr unsigned char kCommonName[] = {0x55, 0x04, 0x03};
    for (const mbedtls_x509_name* item = &certificate.subject; item; item = item->next) {
        if (item->oid.len == sizeof kCommonName &&
            std::memcmp(item->oid.p, kCommonName, sizeof kCommonName) == 0) {
            std::string name(reinterpret_cast<const char*>(item->val.p), item->val.len);
            // The name comes from a stranger. Keep it on one line.
            for (char& c : name) {
                if (static_cast<unsigned char>(c) < ' ' || c == 0x7F) c = '?';
            }
            return name;
        }
    }
    return {};
}

/**
 * Get the identity for a certificate.
 * @param certificate  The certificate.
 */
ServerIdentity identityOf(const mbedtls_x509_crt& certificate) {
    return makeIdentity({certificate.raw.p, certificate.raw.len}, commonName(certificate));
}

/** Get the bytes of a text with its last 0, as Mbed TLS wants PEM text. */
const unsigned char* pemBytes(const std::string& text) {
    return reinterpret_cast<const unsigned char*>(text.c_str());
}

constexpr char kPemBegin[] = "-----BEGIN CERTIFICATE-----\n";
constexpr char kPemEnd[] = "-----END CERTIFICATE-----\n";

}  // namespace

ServerIdentity identityFromPem(const std::string& certificate) {
    useCrypto();
    Pem pem;
    std::size_t used = 0;
    // The text can have the line ends of Windows, thus look for the marks only.
    const std::string begin(kPemBegin, sizeof kPemBegin - 2);
    const std::string end(kPemEnd, sizeof kPemEnd - 2);
    check(mbedtls_pem_read_buffer(pem.get(), begin.c_str(), end.c_str(), pemBytes(certificate),
                                  nullptr, 0, &used),
          "read the certificate");
    std::size_t length = 0;
    const unsigned char* bytes = mbedtls_pem_get_buffer(pem.get(), &length);
    // An old server can have a signature that Mbed TLS does not know. The
    // fingerprint is still correct, and only the name is not available.
    Certificate parsed;
    const bool known = mbedtls_x509_crt_parse_der(parsed.get(), bytes, length) == 0;
    return makeIdentity({bytes, length}, known ? commonName(*parsed.get()) : std::string());
}

void randomBytes(std::span<std::uint8_t> out) {
    useCrypto();
    check(psa_generate_random(out.data(), out.size()), "make random numbers");
}

// --- Credentials ---

struct Credentials::Data {
    Certificate certificate;
    Key key;
};

Credentials::Credentials(Credentials&&) noexcept = default;
Credentials& Credentials::operator=(Credentials&&) noexcept = default;
Credentials::~Credentials() = default;

Credentials Credentials::generate(std::string_view name) {
    useCrypto();
    auto data = std::make_shared<Data>();

    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&attributes, 256);
    psa_set_key_algorithm(&attributes, PSA_ALG_ECDSA(PSA_ALG_ANY_HASH));
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_EXPORT |
                                             PSA_KEY_USAGE_COPY);
    mbedtls_svc_key_id_t id = MBEDTLS_SVC_KEY_ID_INIT;
    check(psa_generate_key(&attributes, &id), "make a private key");
    const int copied = mbedtls_pk_copy_from_psa(id, data->key.get());
    psa_destroy_key(id);
    check(copied, "make a private key");

    // The name goes in a list with commas, thus use only simple characters.
    std::string subject = "CN=";
    for (const char c : name.substr(0, 64)) {
        const bool simple = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_';
        subject += simple ? c : '-';
    }
    if (name.empty()) subject += "SolidVNC";

    std::array<unsigned char, 16> serial{};
    check(psa_generate_random(serial.data(), serial.size()), "make a certificate");
    serial[0] = static_cast<unsigned char>((serial[0] & 0x7F) | 1);  // Positive and not 0.

    // The clock of an old computer is frequently wrong, thus the certificate
    // has no practical end. A client examines the fingerprint, not the dates.
    CertificateWriter writer;
    mbedtls_x509write_crt_set_version(writer.get(), MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(writer.get(), MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(writer.get(), data->key.get());
    mbedtls_x509write_crt_set_issuer_key(writer.get(), data->key.get());
    const char* const action = "make a certificate";
    check(mbedtls_x509write_crt_set_serial_raw(writer.get(), serial.data(), serial.size()), action);
    check(mbedtls_x509write_crt_set_subject_name(writer.get(), subject.c_str()), action);
    check(mbedtls_x509write_crt_set_issuer_name(writer.get(), subject.c_str()), action);
    check(mbedtls_x509write_crt_set_validity(writer.get(), "19950101000000", "99991231235959"),
          action);
    check(mbedtls_x509write_crt_set_basic_constraints(writer.get(), 0, -1), action);

    std::array<unsigned char, 2048> bytes;
    const int length = mbedtls_x509write_crt_der(writer.get(), bytes.data(), bytes.size());
    check(length, action);
    // The function writes at the end of the buffer.
    check(mbedtls_x509_crt_parse_der(data->certificate.get(),
                                     bytes.data() + bytes.size() - length,
                                     static_cast<std::size_t>(length)),
          action);
    return Credentials(std::move(data));
}

Credentials Credentials::fromPem(const std::string& certificate, const std::string& key) {
    useCrypto();
    auto data = std::make_shared<Data>();
    const int result = mbedtls_x509_crt_parse(data->certificate.get(), pemBytes(certificate),
                                              certificate.size() + 1);
    // A result of more than 0 is the number of certificates with an error.
    if (result > 0) throw EncryptionError("Cannot read the certificate.");
    check(result, "read the certificate");
    check(mbedtls_pk_parse_key(data->key.get(), pemBytes(key), key.size() + 1, nullptr, 0),
          "read the private key");
    check(mbedtls_pk_check_pair(&data->certificate->pk, data->key.get()),
          "use the private key with this certificate");
    return Credentials(std::move(data));
}

std::string Credentials::certificatePem() const {
    std::string all;
    for (const mbedtls_x509_crt* item = data_->certificate.get(); item; item = item->next) {
        std::vector<unsigned char> text(item->raw.len * 2 + 256);
        std::size_t length = 0;
        check(mbedtls_pem_write_buffer(kPemBegin, kPemEnd, item->raw.p, item->raw.len,
                                       text.data(), text.size(), &length),
              "write the certificate");
        all += reinterpret_cast<const char*>(text.data());
    }
    return all;
}

std::string Credentials::keyPem() const {
    std::vector<unsigned char> text(16 * 1024);
    const int result = mbedtls_pk_write_key_pem(data_->key.get(), text.data(), text.size());
    std::string pem = reinterpret_cast<const char*>(text.data());
    mbedtls_platform_zeroize(text.data(), text.size());
    check(result, "write the private key");
    return pem;
}

ServerIdentity Credentials::identity() const { return identityOf(*data_->certificate.get()); }

// --- The connection ---

/**
 * The connection between Mbed TLS and the inner stream.
 *
 * Mbed TLS permits only one thread at a time, but a VNC session reads and
 * writes at the same time. Thus Mbed TLS uses only the two buffers, for a
 * short time and with a lock. The slow network calls are out of the lock.
 */
struct TlsStream::Engine {
    /**
     * Make an engine.
     * @param stream  The inner stream.
     */
    explicit Engine(Stream& stream) : inner(stream) {}

    /**
     * Set the values that the client and the server share.
     * @param endpoint  MBEDTLS_SSL_IS_CLIENT or MBEDTLS_SSL_IS_SERVER.
     * @param list      The cipher suites.
     */
    void configure(int endpoint, std::vector<int> list) {
        check(mbedtls_ssl_config_defaults(config.get(), endpoint, MBEDTLS_SSL_TRANSPORT_STREAM,
                                          MBEDTLS_SSL_PRESET_DEFAULT),
              "prepare the encryption");
        suites = std::move(list);
        suites.push_back(0);  // The end of the list.
        mbedtls_ssl_conf_ciphersuites(config.get(), suites.data());
        // The caller examines the certificate. Mbed TLS still examines the
        // signature that shows that the server has the private key.
        mbedtls_ssl_conf_authmode(config.get(), MBEDTLS_SSL_VERIFY_NONE);
        if (std::getenv("TRY_NOTICKET")) {
            mbedtls_ssl_conf_session_tickets(config.get(), MBEDTLS_SSL_SESSION_TICKETS_DISABLED);
        }
        if (std::getenv("TRY_NOMODES")) {
            mbedtls_ssl_conf_tls13_key_exchange_modes(
                config.get(), MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL);
        }
    }

    /** Do the messages that start the encryption. */
    void handshake() {
        check(mbedtls_ssl_setup(context.get(), config.get()), "prepare the encryption");
        mbedtls_ssl_set_bio(context.get(), this, &Engine::store, &Engine::load, nullptr);
        for (;;) {
            const int result = mbedtls_ssl_handshake(context.get());
            // This also sends the alert that tells the cause of a failure.
            flush();
            if (result == 0) return;
            if (result != MBEDTLS_ERR_SSL_WANT_READ) check(result, "make a secure connection");
            if (!receive()) {
                throw EncryptionError("The other computer refused the secure connection.");
            }
        }
    }

    /**
     * Get data from the network. Mbed TLS also asks for data after a message
     * that is not for the caller, for example a session ticket. The data
     * after this message can be here already.
     * @return False at the end of the stream.
     */
    bool receive() {
        {
            const std::scoped_lock lock(mutex);
            if (inputStart < input.size()) return true;
        }
        const std::size_t count = inner.readSome(arrived);
        const std::scoped_lock lock(mutex);
        input.assign(arrived.begin(), arrived.begin() + static_cast<std::ptrdiff_t>(count));
        inputStart = 0;
        return count > 0;
    }

    /** Send the encrypted data. Only one thread at a time can call this function. */
    void flush() {
        {
            const std::scoped_lock lock(mutex);
            sending.swap(output);
            output.clear();
        }
        if (!sending.empty()) inner.write(sending);
    }

    /**
     * Take encrypted data that arrived. Mbed TLS calls this function.
     * @param self    The engine.
     * @param target  The destination.
     * @param size    The maximum number of bytes.
     */
    static int load(void* self, unsigned char* target, std::size_t size) {
        auto& engine = *static_cast<Engine*>(self);
        const std::size_t count = std::min(size, engine.input.size() - engine.inputStart);
        if (count == 0) return MBEDTLS_ERR_SSL_WANT_READ;
        std::memcpy(target, engine.input.data() + engine.inputStart, count);
        engine.inputStart += count;
        return static_cast<int>(count);
    }

    /**
     * Keep encrypted data for flush(). Mbed TLS calls this function.
     * @param self  The engine.
     * @param data  The data.
     * @param size  The number of bytes.
     */
    static int store(void* self, const unsigned char* data, std::size_t size) {
        auto& engine = *static_cast<Engine*>(self);
        engine.output.insert(engine.output.end(), data, data + size);
        return static_cast<int>(size);
    }

    Stream& inner;
    // The configuration points to these two objects.
    std::shared_ptr<const void> credentials;
    std::vector<int> suites;
    Config config;
    Context context;

    std::mutex mutex;  ///< Protects the context and the two buffers.
    std::vector<unsigned char> input;
    std::size_t inputStart = 0;
    std::vector<unsigned char> output;

    std::vector<unsigned char> arrived = std::vector<unsigned char>(kReadSize);  ///< For receive().
    std::mutex writeMutex;                                                       ///< For flush().
    std::vector<unsigned char> sending;
};

TlsStream::TlsStream(std::unique_ptr<Engine> engine) : engine_(std::move(engine)) {}
TlsStream::~TlsStream() = default;

std::unique_ptr<TlsStream> TlsStream::connect(Stream& inner, const ClientSettings& settings) {
    useCrypto();
    auto engine = std::make_unique<Engine>(inner);
    engine->configure(MBEDTLS_SSL_IS_CLIENT, settings.anonymous
                                                 ? std::vector<int>{kAnonymousSuite}
                                                 : selectSuites(settings.minimumKeyBits,
                                                                settings.oldCiphers));
    if (settings.anonymous || std::getenv("TRY_TLS12")) {
        // TLS 1.3 always has a certificate.
        mbedtls_ssl_conf_max_tls_version(engine->config.get(), MBEDTLS_SSL_VERSION_TLS1_2);
    }
    engine->handshake();
    return std::unique_ptr<TlsStream>(new TlsStream(std::move(engine)));
}

std::unique_ptr<TlsStream> TlsStream::accept(Stream& inner, const Credentials& credentials,
                                             const ServerSettings& settings) {
    useCrypto();
    auto engine = std::make_unique<Engine>(inner);
    engine->configure(MBEDTLS_SSL_IS_SERVER, selectSuites(settings.minimumKeyBits));
    engine->credentials = credentials.data_;
    check(mbedtls_ssl_conf_own_cert(engine->config.get(), credentials.data_->certificate.get(),
                                    credentials.data_->key.get()),
          "use the certificate");
    engine->handshake();
    return std::unique_ptr<TlsStream>(new TlsStream(std::move(engine)));
}

std::size_t TlsStream::readSome(std::span<std::uint8_t> out) {
    for (;;) {
        int result = 0;
        {
            const std::scoped_lock lock(engine_->mutex);
            result = mbedtls_ssl_read(engine_->context.get(), out.data(), out.size());
        }
        if (result > 0) return static_cast<std::size_t>(result);
        switch (result) {
            case MBEDTLS_ERR_SSL_WANT_READ:
                if (!engine_->receive()) return 0;
                break;
            case MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET:
                break;  // SolidVNC does not continue old TLS sessions.
            case 0:
            case MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY:
                return 0;
            case MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE: {
                const std::scoped_lock lock(engine_->mutex);
                throw EncryptionError(
                    "The other computer stopped the encrypted connection (TLS alert " +
                    std::to_string(mbedtls_ssl_get_fatal_alert(engine_->context.get())) + ").");
            }
            default:
                check(result, "read the encrypted data");
        }
    }
}

void TlsStream::write(std::span<const std::uint8_t> data) {
    // This lock keeps the encrypted records in their sequence.
    const std::scoped_lock writing(engine_->writeMutex);
    while (!data.empty()) {
        int result = 0;
        {
            const std::scoped_lock lock(engine_->mutex);
            result = mbedtls_ssl_write(engine_->context.get(), data.data(), data.size());
        }
        check(result, "encrypt the data");
        data = data.subspan(static_cast<std::size_t>(result));
        engine_->flush();
    }
}

void TlsStream::shutdown() noexcept { engine_->inner.shutdown(); }

int TlsStream::keyBits() const {
    const mbedtls_ssl_ciphersuite_t* suite = mbedtls_ssl_ciphersuite_from_id(
        mbedtls_ssl_get_ciphersuite_id_from_ssl(engine_->context.get()));
    return suite ? static_cast<int>(mbedtls_ssl_ciphersuite_get_cipher_key_bitlen(suite)) : 0;
}

std::string TlsStream::description() const {
    const std::string suite = mbedtls_ssl_get_ciphersuite(engine_->context.get());
    const bool chacha = suite.find("CHACHA") != std::string::npos;
    const bool version13 = mbedtls_ssl_get_version_number(engine_->context.get()) ==
                           MBEDTLS_SSL_VERSION_TLS1_3;
    return std::string(version13 ? "TLS 1.3" : "TLS 1.2") + ", " + std::to_string(keyBits()) +
           "-bit " + (chacha ? "ChaCha20" : "AES");
}

std::optional<ServerIdentity> TlsStream::identity() const {
    const mbedtls_x509_crt* certificate = mbedtls_ssl_get_peer_cert(engine_->context.get());
    if (certificate == nullptr) return std::nullopt;
    return identityOf(*certificate);
}

std::vector<std::uint8_t> TlsStream::publicKey() const {
    const mbedtls_x509_crt* certificate = mbedtls_ssl_get_peer_cert(engine_->context.get());
    if (certificate == nullptr) return {};
    const mbedtls_x509_buf& key = certificate->pk_raw;
    return {key.p, key.p + key.len};
}

}  // namespace solidvnc::tls
