// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "license.h"

#include <psa/crypto.h>

#include <algorithm>
#include <initializer_list>
#include <string_view>

#include "crypto.h"
#include "der.h"

namespace solidvnc::rdp {
namespace {

/** The types of the messages (MS-RDPELE 2.2.2). */
enum class Message : std::uint8_t {
    Request = 0x01,
    Challenge = 0x02,
    NewLicense = 0x03,
    UpgradeLicense = 0x04,
    NewLicenseRequest = 0x13,
    ChallengeResponse = 0x15,
    Error = 0xFF,
};

/** The types of the parts with a length. */
enum class Blob : std::uint16_t { Random = 2, Encrypted = 9, UserName = 15, ComputerName = 16 };

constexpr std::uint8_t kVersion = 3;
constexpr std::size_t kMaxModulus = 512;
constexpr std::uint32_t kPlatform = 0x04000100;  ///< Windows NT, from a different company.

using Words = std::vector<std::uint32_t>;

/**
 * Change little-endian bytes to words.
 * @param bytes  The bytes.
 * @param count  The number of words. It must be sufficient.
 */
Words toWords(ByteView bytes, std::size_t count) {
    Words words(count);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        words[i / 4] |= std::uint32_t{bytes[i]} << (i % 4 * 8);
    }
    return words;
}

/**
 * Add two values and keep the result below a limit.
 * @param value    The first value. The sum replaces it.
 * @param other    The second value. It can be the same object.
 * @param modulus  The limit. The two values must be below it.
 */
void addModulo(Words& value, const Words& other, const Words& modulus) {
    std::uint64_t carry = 0;
    for (std::size_t i = 0; i < value.size(); ++i) {
        carry += std::uint64_t{value[i]} + other[i];
        value[i] = static_cast<std::uint32_t>(carry);
        carry >>= 32;
    }
    const bool larger = carry != 0 || !std::lexicographical_compare(value.rbegin(), value.rend(),
                                                                    modulus.rbegin(), modulus.rend());
    if (!larger) return;
    std::uint64_t borrow = 0;
    for (std::size_t i = 0; i < value.size(); ++i) {
        const std::uint64_t difference = std::uint64_t{value[i]} - modulus[i] - borrow;
        value[i] = static_cast<std::uint32_t>(difference);
        borrow = difference >> 63;
    }
}

/**
 * Multiply two values. The method is simple and slow, but the client does
 * this only some times in a session.
 * @param a        The first value.
 * @param b        The second value.
 * @param modulus  The limit.
 */
Words multiplyModulo(const Words& a, const Words& b, const Words& modulus) {
    Words result(modulus.size());
    for (std::size_t bit = a.size() * 32; bit-- > 0;) {
        addModulo(result, result, modulus);
        if (a[bit / 32] >> (bit % 32) & 1) addModulo(result, b, modulus);
    }
    return result;
}

/**
 * Calculate a SHA-1 value of some parts that follow each other.
 * @param parts  The parts.
 */
std::array<std::uint8_t, 20> sha1(std::initializer_list<ByteView> parts) {
    Bytes data;
    for (const ByteView part : parts) data.insert(data.end(), part.begin(), part.end());
    std::array<std::uint8_t, 20> hash{};
    std::size_t length = 0;
    tls::useCrypto();
    tls::check(psa_hash_compute(PSA_ALG_SHA_1, data.data(), data.size(), hash.data(), hash.size(),
                                &length),
               "calculate a hash");
    return hash;
}

/**
 * Make 48 bytes from a secret (MS-RDPELE 5.1.3).
 * @param secret  The secret, with 48 bytes.
 * @param first   The first random value.
 * @param second  The second random value.
 */
Bytes expandSecret(ByteView secret, ByteView first, ByteView second) {
    Bytes result;
    for (const std::string_view text : {"A", "BB", "CCC"}) {
        const Bytes label(text.begin(), text.end());
        const Hash128 part = md5({secret, sha1({label, secret, first, second})});
        result.insert(result.end(), part.begin(), part.end());
    }
    return result;
}

/**
 * Add a part with its type and length.
 * @param out   The message.
 * @param type  The type.
 * @param data  The data.
 */
void addBlob(PduWriter& out, Blob type, ByteView data) {
    out.le16(static_cast<std::uint32_t>(type)).le16(static_cast<std::uint32_t>(data.size()));
    out.add(data);
}

/**
 * Read a part with its type and length.
 * @param in  The message.
 */
PduReader readBlob(PduReader& in) {
    in.skip(2);
    return in.part(in.u16());
}

/**
 * Make a message.
 * @param type      The type.
 * @param contents  The contents.
 */
Bytes makeMessage(Message type, const PduWriter& contents) {
    PduWriter out;
    out.u8(static_cast<std::uint8_t>(type)).u8(kVersion);
    out.le16(static_cast<std::uint32_t>(contents.size() + 4)).add(contents.data());
    return {out.data().begin(), out.data().end()};
}

/** Stop because the key of the server is not correct. */
[[noreturn]] void failKey() {
    throw ProtocolError("The license certificate of the server is not correct.");
}

/**
 * Read the short form of a certificate (MS-RDPBCGR 2.2.1.4.3.1.1).
 * @param in  The certificate.
 */
LicenseKey readShortCertificate(PduReader in) {
    constexpr std::uint32_t kRsa = 0x31415352;
    constexpr std::size_t kPadding = 8;
    in.skip(4 + 4 + 2);
    PduReader key = in.part(in.u16());
    if (key.u32() != kRsa) failKey();
    const std::size_t length = key.u32();
    key.skip(4 + 4);
    LicenseKey result;
    result.exponent = key.u32();
    if (length <= kPadding) failKey();
    const ByteView modulus = key.take(length - kPadding);
    result.modulus.assign(modulus.begin(), modulus.end());
    return result;
}

/**
 * Read the key from a list of X.509 certificates. The last one is for the server.
 * @param in  The list.
 */
LicenseKey readCertificateList(PduReader in) {
    PduReader last({});
    for (std::uint32_t count = in.u32(); count > 0; --count) last = in.part(in.u32());
    PduReader certificate = readDer(last, DerTag::Sequence);
    PduReader contents = readDer(certificate, DerTag::Sequence);
    if (nextIs(contents, contextTag(0))) static_cast<void>(readDer(contents, contextTag(0)));
    static_cast<void>(readDer(contents, DerTag::Integer));
    // The algorithm, the issuer, the dates and the name.
    for (int i = 0; i < 4; ++i) static_cast<void>(readDer(contents, DerTag::Sequence));
    PduReader info = readDer(contents, DerTag::Sequence);
    static_cast<void>(readDer(info, DerTag::Sequence));
    PduReader bits = readDer(info, DerTag::BitString);
    bits.skip(1);
    PduReader key = readDer(bits, DerTag::Sequence);
    const ByteView modulus = readDer(key, DerTag::Integer).rest();
    LicenseKey result;
    result.modulus.assign(modulus.rbegin(), modulus.rend());
    result.exponent = readDerNumber(key);
    return result;
}

/**
 * Read the key of a server.
 * @param in  The certificate.
 */
LicenseKey readCertificate(PduReader in) {
    constexpr std::uint32_t kShort = 1;
    constexpr std::uint32_t kList = 2;
    const std::uint32_t version = in.u32() & 0x7FFFFFFF;
    if (version != kShort && version != kList) failKey();
    LicenseKey key = version == kShort ? readShortCertificate(in) : readCertificateList(in);
    while (!key.modulus.empty() && key.modulus.back() == 0) key.modulus.pop_back();
    return key;
}

}  // namespace

Bytes rsaEncrypt(const LicenseKey& key, ByteView value) {
    if (key.modulus.size() <= value.size() || key.modulus.size() > kMaxModulus) failKey();
    const std::size_t count = (key.modulus.size() + 3) / 4;
    const Words modulus = toWords(key.modulus, count);
    const Words base = toWords(value, count);
    Words result(count);
    result[0] = 1;
    for (int bit = 31; bit >= 0; --bit) {
        result = multiplyModulo(result, result, modulus);
        if (key.exponent >> bit & 1) result = multiplyModulo(result, base, modulus);
    }
    Bytes bytes(key.modulus.size());
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<std::uint8_t>(result[i / 4] >> (i % 4 * 8));
    }
    return bytes;
}

Bytes License::answer(ByteView message) {
    constexpr std::uint32_t kValidClient = 7;
    constexpr std::uint32_t kNoLicenseServer = 6;
    PduReader in(message);
    const auto type = static_cast<Message>(in.u8());
    in.skip(3);
    switch (type) {
        case Message::Request: return request(in);
        case Message::Challenge: return prove(in);
        case Message::NewLicense:
        case Message::UpgradeLicense: complete_ = true; return {};
        case Message::Error: {
            const std::uint32_t code = in.u32();
            complete_ = code == kValidClient;
            if (complete_) return {};
            if (code == kNoLicenseServer) {
                throw RefusedError("The server cannot find its Remote Desktop license server.");
            }
            throw RefusedError("The server gave no Remote Desktop license (code " +
                               std::to_string(code) + ").");
        }
        default: throw ProtocolError("The license message of the server is not correct.");
    }
}

Bytes License::request(PduReader in) {
    const ByteView server = in.take(32);
    in.skip(4);
    in.skip(in.u32());  // The company.
    in.skip(in.u32());  // The product.
    static_cast<void>(readBlob(in));
    const LicenseKey key = readCertificate(readBlob(in));

    const Bytes master = expandSecret(random_.secret, random_.client, server);
    const Bytes keys = expandSecret(master, server, random_.client);
    std::copy_n(keys.begin(), macKey_.size(), macKey_.begin());
    dataKey_ = md5({ByteView(keys).subspan(16, 16), random_.client, server});

    Bytes secret = rsaEncrypt(key, random_.secret);
    secret.resize(secret.size() + 8);
    /** Get a text with the 0 at its end. */
    const auto text = [](const std::string& value) {
        return ByteView(reinterpret_cast<const std::uint8_t*>(value.c_str()), value.size() + 1);
    };
    PduWriter out;
    out.le32(1).le32(kPlatform).add(random_.client);  // 1 is RSA.
    addBlob(out, Blob::Random, secret);
    addBlob(out, Blob::UserName, text(user_));
    addBlob(out, Blob::ComputerName, text(computer_));
    return makeMessage(Message::NewLicenseRequest, out);
}

Bytes License::prove(PduReader in) const {
    if (!dataKey_) throw ProtocolError("The license message came at an incorrect time.");
    in.skip(4);
    const ByteView encrypted = readBlob(in).rest();
    Bytes challenge(encrypted.begin(), encrypted.end());
    Rc4(*dataKey_).apply(challenge);
    const Hash128 expected = mac(challenge);
    const ByteView received = in.take(expected.size());
    if (!std::equal(expected.begin(), expected.end(), received.begin())) {
        throw ProtocolError("The license challenge of the server is not correct.");
    }

    PduWriter response;
    response.le16(0x0100).le16(0x0100).le16(3);  // The version, a Windows client, all details.
    response.le16(static_cast<std::uint32_t>(challenge.size())).add(challenge);
    // The server knows the same computer again by this number.
    Bytes hardware(20);
    for (int i = 0; i < 4; ++i) hardware[static_cast<std::size_t>(i)] = kPlatform >> (8 * i) & 0xFF;
    const Bytes name(computer_.begin(), computer_.end());
    const Hash128 number = md5({name});
    std::copy(number.begin(), number.end(), hardware.begin() + 4);

    Bytes data(response.data().begin(), response.data().end());
    data.insert(data.end(), hardware.begin(), hardware.end());
    PduWriter out;
    /** Encrypt a part. Each part starts the cipher again. */
    const auto addEncrypted = [&](ByteView part) {
        Bytes copy(part.begin(), part.end());
        Rc4(*dataKey_).apply(copy);
        addBlob(out, Blob::Encrypted, copy);
    };
    addEncrypted(response.data());
    addEncrypted(hardware);
    out.add(mac(data));
    return makeMessage(Message::ChallengeResponse, out);
}

Hash128 License::mac(ByteView data) const {
    const Bytes inner(40, 0x36);
    const Bytes outer(48, 0x5C);
    PduWriter size;
    size.le32(static_cast<std::uint32_t>(data.size()));
    return md5({macKey_, outer, sha1({macKey_, inner, size.data(), data})});
}

}  // namespace solidvnc::rdp
