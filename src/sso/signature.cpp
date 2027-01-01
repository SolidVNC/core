// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "signature.h"

#include <psa/crypto.h>

#include <algorithm>

#include "crypto.h"

namespace solidvnc::sso {
namespace {

/** One signature method. */
struct Method {
    std::string_view name;
    std::string_view keyType;
    psa_key_type_t type;
    psa_algorithm_t algorithm;
    std::size_t minimumBits;
};

// "none" and the methods with a shared secret are not here, because anyone
// could make such a token.
constexpr Method kMethods[] = {
    {"RS256", "RSA", PSA_KEY_TYPE_RSA_PUBLIC_KEY, PSA_ALG_RSA_PKCS1V15_SIGN(PSA_ALG_SHA_256), 2048},
    {"PS256", "RSA", PSA_KEY_TYPE_RSA_PUBLIC_KEY, PSA_ALG_RSA_PSS(PSA_ALG_SHA_256), 2048},
    {"ES256", "EC", PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1), PSA_ALG_ECDSA(PSA_ALG_SHA_256), 256},
};

/**
 * Find a signature method.
 * @param name  The name.
 * @return The method, or null.
 */
const Method* findMethod(std::string_view name) {
    const auto* found = std::ranges::find(kMethods, name, &Method::name);
    return found == std::end(kMethods) ? nullptr : found;
}

/**
 * Add a DER value.
 * @param out   The destination.
 * @param tag   The type of the value.
 * @param data  The value, with up to 65535 bytes.
 */
void putDer(std::vector<std::uint8_t>& out, std::uint8_t tag, std::span<const std::uint8_t> data) {
    out.push_back(tag);
    if (data.size() >= 0x80) {
        out.push_back(0x82);
        out.push_back(static_cast<std::uint8_t>(data.size() >> 8));
    }
    out.push_back(static_cast<std::uint8_t>(data.size()));
    out.insert(out.end(), data.begin(), data.end());
}

/**
 * Add a positive DER number.
 * @param out     The destination.
 * @param number  The big-endian number.
 */
void putDerNumber(std::vector<std::uint8_t>& out, std::span<const std::uint8_t> number) {
    while (!number.empty() && number[0] == 0) number = number.subspan(1);
    // A first bit of 1 would make the number negative.
    std::vector<std::uint8_t> value(1, 0);
    if (!number.empty() && number[0] < 0x80) value.clear();
    value.insert(value.end(), number.begin(), number.end());
    putDer(out, 0x02, value);
}

/**
 * Get the bytes of a text.
 * @param text  The text.
 */
const std::uint8_t* bytesOf(std::string_view text) { return reinterpret_cast<const std::uint8_t*>(text.data()); }

}  // namespace

std::array<std::uint8_t, 32> sha256(std::string_view text) {
    tls::useCrypto();
    std::array<std::uint8_t, 32> hash{};
    std::size_t length = 0;
    tls::check(psa_hash_compute(PSA_ALG_SHA_256, bytesOf(text), text.size(), hash.data(), hash.size(), &length),
               "calculate a SHA-256 value");
    return hash;
}

std::vector<std::uint8_t> makeRsaKey(std::span<const std::uint8_t> modulus, std::span<const std::uint8_t> exponent) {
    constexpr std::size_t kMaxNumber = 2048;  // 16384 bits. The library has a lower limit.
    std::vector<std::uint8_t> key;
    if (modulus.size() > kMaxNumber || exponent.size() > kMaxNumber) return key;
    std::vector<std::uint8_t> numbers;
    putDerNumber(numbers, modulus);
    putDerNumber(numbers, exponent);
    // A length of 128 to 255 in the long form is not correct DER, but such a
    // small key is not permitted.
    putDer(key, 0x30, numbers);
    return key;
}

std::string_view keyType(std::string_view algorithm) {
    const Method* method = findMethod(algorithm);
    return method != nullptr ? method->keyType : std::string_view();
}

bool verifySignature(std::string_view algorithm, std::span<const std::uint8_t> key, std::string_view text,
                     std::span<const std::uint8_t> signature) {
    const Method* method = findMethod(algorithm);
    if (method == nullptr) return false;
    tls::useCrypto();
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, method->type);
    psa_set_key_algorithm(&attributes, method->algorithm);
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_VERIFY_MESSAGE);
    psa_key_id_t id = PSA_KEY_ID_NULL;
    if (psa_import_key(&attributes, key.data(), key.size(), &id) != PSA_SUCCESS) return false;
    bool good = psa_get_key_attributes(id, &attributes) == PSA_SUCCESS &&
                psa_get_key_bits(&attributes) >= method->minimumBits;
    good = good && psa_verify_message(id, method->algorithm, bytesOf(text), text.size(), signature.data(),
                                      signature.size()) == PSA_SUCCESS;
    psa_destroy_key(id);
    return good;
}

}  // namespace solidvnc::sso
