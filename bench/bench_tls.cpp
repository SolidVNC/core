// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the encryption: the ciphers, the start of a connection and the
// catchphrase. Refer to docs/benchmarks.md.
//
//   bench_tls [ROUNDS]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <vector>

#include "crypto.h"
#include "pipe.h"
#include "solidvnc/tls/tls_stream.h"

using namespace solidvnc;

namespace {

/**
 * Measure an action. The fastest round has the least noise from the system.
 * @param rounds  The number of rounds.
 * @param action  The action.
 * @return The time of the fastest round in milliseconds.
 */
template <class Action>
double fastest(int rounds, Action action) {
    double best = 1e9;
    for (int round = 0; round < rounds; ++round) {
        const auto start = std::chrono::steady_clock::now();
        action();
        const std::chrono::duration<double, std::milli> time =
            std::chrono::steady_clock::now() - start;
        best = std::min(best, time.count());
    }
    return best;
}

/** One cipher of TLS. */
struct Cipher {
    const char* name;
    psa_key_type_t type;
    int bits;
    psa_algorithm_t algorithm;
};

/**
 * Print the decryption speed of a cipher.
 * @param cipher  The cipher.
 * @param rounds  The number of rounds.
 */
void measureCipher(const Cipher& cipher, int rounds) {
    constexpr std::size_t kRecord = 16 * 1024;
    constexpr int kRecords = 16;
    const std::vector<unsigned char> key(static_cast<std::size_t>(cipher.bits / 8), 0x42);
    const std::vector<unsigned char> nonce(12, 0x24);
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, cipher.type);
    psa_set_key_algorithm(&attributes, cipher.algorithm);
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_ENCRYPT | PSA_KEY_USAGE_DECRYPT);
    mbedtls_svc_key_id_t id = MBEDTLS_SVC_KEY_ID_INIT;
    tls::check(psa_import_key(&attributes, key.data(), key.size(), &id), "import a key");

    const std::vector<unsigned char> plain(kRecord, 0x11);
    std::vector<unsigned char> encrypted(kRecord + 16), result(kRecord);
    std::size_t length = 0;
    tls::check(psa_aead_encrypt(id, cipher.algorithm, nonce.data(), nonce.size(), nullptr, 0,
                                plain.data(), plain.size(), encrypted.data(), encrypted.size(),
                                &length),
               "encrypt");
    const double time = fastest(rounds, [&] {
        for (int i = 0; i < kRecords; ++i) {
            tls::check(psa_aead_decrypt(id, cipher.algorithm, nonce.data(), nonce.size(), nullptr,
                                        0, encrypted.data(), encrypted.size(), result.data(),
                                        result.size(), &length),
                       "decrypt");
        }
    });
    psa_destroy_key(id);
    std::printf("%-24s %9.1f MB/s\n", cipher.name, kRecord * kRecords / time / 1000);
}

}  // namespace

/**
 * Start the program.
 * @param count   The number of arguments.
 * @param values  The arguments.
 */
int main(int count, char** values) {
    const int rounds = count > 1 ? std::max(1, std::atoi(values[1])) : 50;
    tls::useCrypto();
    for (const Cipher& cipher : {
             Cipher{"AES-256-GCM", PSA_KEY_TYPE_AES, 256, PSA_ALG_GCM},
             Cipher{"AES-128-GCM", PSA_KEY_TYPE_AES, 128, PSA_ALG_GCM},
             Cipher{"ChaCha20-Poly1305", PSA_KEY_TYPE_CHACHA20, 256, PSA_ALG_CHACHA20_POLY1305},
         }) {
        measureCipher(cipher, rounds);
    }

    const tls::Credentials credentials = tls::Credentials::generate("bench");
    std::printf("%-24s %9.2f ms\n", "Start, both computers", fastest(rounds, [&] {
        auto [client, server] = test::makePipe();
        auto accepted = std::async(std::launch::async, [&, stream = server.get()] {
            return tls::TlsStream::accept(*stream, credentials);
        });
        const auto connected = tls::TlsStream::connect(*client, {});
        accepted.get();
    }));
    std::printf("%-24s %9.2f ms\n", "Fingerprint and words",
                fastest(rounds, [&] { credentials.identity(); }));
    return 0;
}
