// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <array>
#include <cstdint>
#include <iterator>
#include <vector>

#include "crypto.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::tls {
namespace {

using Hash = std::array<unsigned char, 32>;

const char* const kWords[] = {
#include "words.inc"
};
static_assert(std::size(kWords) == 7776);

// 5 words of 7776 have 64 bits. The rounds add the work of 12 more bits for
// an attacker who looks for a certificate with the same catchphrase.
constexpr int kWordCount = 5;
constexpr int kRounds = 4096;
constexpr std::string_view kPurpose = "SolidVNC catchphrase 1";

/**
 * Calculate a SHA-256 value.
 * @param data  The data.
 */
Hash sha256(std::span<const unsigned char> data) {
    Hash hash{};
    std::size_t length = 0;
    check(psa_hash_compute(PSA_ALG_SHA_256, data.data(), data.size(), hash.data(), hash.size(),
                           &length),
          "calculate a fingerprint");
    return hash;
}

/**
 * Write a hash as "AB:CD:...".
 * @param hash  The hash.
 */
std::string hexText(const Hash& hash) {
    constexpr char kDigits[] = "0123456789ABCDEF";
    std::string text;
    for (const unsigned char byte : hash) {
        if (!text.empty()) text += ':';
        text += kDigits[byte >> 4];
        text += kDigits[byte & 15];
    }
    return text;
}

/**
 * Make the words for a fingerprint. docs/encryption.md gives the method.
 * @param fingerprint  The fingerprint.
 */
std::string makeCatchphrase(const Hash& fingerprint) {
    std::vector<unsigned char> input(kPurpose.begin(), kPurpose.end());
    input.insert(input.end(), fingerprint.begin(), fingerprint.end());
    Hash hash = sha256(input);
    for (int round = 1; round < kRounds; ++round) hash = sha256(hash);

    std::string phrase;
    for (int word = 0; word < kWordCount; ++word) {
        const unsigned char* p = hash.data() + word * 4;
        const std::uint32_t number = std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 |
                                     std::uint32_t{p[2]} << 8 | p[3];
        if (word > 0) phrase += ' ';
        phrase += kWords[number % std::size(kWords)];
    }
    return phrase;
}

}  // namespace

ServerIdentity makeIdentity(std::span<const unsigned char> certificate, std::string subject) {
    const Hash fingerprint = sha256(certificate);
    return {hexText(fingerprint), makeCatchphrase(fingerprint), std::move(subject)};
}

SignInBinding signInBinding(const std::string& fingerprint, std::span<const std::uint8_t, 32> random) {
    constexpr std::string_view kSignInPurpose = "SolidVNC sign-in 1";
    std::vector<unsigned char> input(kSignInPurpose.begin(), kSignInPurpose.end());
    input.insert(input.end(), fingerprint.begin(), fingerprint.end());
    input.insert(input.end(), random.begin(), random.end());
    return sha256(input);
}

}  // namespace solidvnc::tls
