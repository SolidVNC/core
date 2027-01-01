#include <cstdio>
#include <cstdlib>
#include <thread>
// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "credssp.h"

#include <psa/crypto.h>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <optional>
#include <string_view>

#include "crypto.h"
#include "der.h"
#include "solidvnc/tls/random.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::rdp {
namespace {

constexpr std::uint32_t kVersion = 6;
/** Older servers do not use the random number, and have a weaker proof of the key. */
constexpr std::uint32_t kFirstWithNonce = 5;
constexpr std::size_t kMaxMessage = 32 * 1024;

using Nonce = std::array<std::uint8_t, 32>;

/** The contents of a TSRequest. An empty item is not in the message. */
struct Request {
    std::uint32_t version = kVersion;
    Bytes token;
    Bytes credentials;
    Bytes keyProof;
    std::uint32_t error = 0;  ///< The NTSTATUS code of the server.
    Bytes nonce;
};

/**
 * Make a message.
 * @param request  The contents.
 */
Bytes encode(const Request& request) {
    Bytes items = derItem(contextTag(0), {derInteger(request.version)});
    /** Add one item with its number. */
    const auto add = [&](int number, const Bytes& contents) {
        const Bytes item = derItem(contextTag(number), {contents});
        items.insert(items.end(), item.begin(), item.end());
    };
    /** Add an item with bytes, if there are some. */
    const auto addBytes = [&](int number, const Bytes& data) {
        if (!data.empty()) add(number, derItem(DerTag::OctetString, {data}));
    };
    if (!request.token.empty()) {
        const Bytes token = derItem(contextTag(0), {derItem(DerTag::OctetString, {request.token})});
        add(1, derItem(DerTag::Sequence, {derItem(DerTag::Sequence, {token})}));
    }
    addBytes(2, request.credentials);
    addBytes(3, request.keyProof);
    addBytes(5, request.nonce);
    return derItem(DerTag::Sequence, {items});
}

/**
 * Read a message from the connection.
 * @param reader  The connection.
 */
Request receive(ByteReader& reader) {
    ByteView contents;
    try {
        const bool correct = reader.u8() == static_cast<int>(DerTag::Sequence);
        std::size_t length = reader.u8();
        if (length & 0x80) {
            std::size_t count = length & 0x7F;
            for (length = 0; count > 0 && length <= kMaxMessage; --count) {
                length = length << 8 | reader.u8();
            }
        }
        if (!correct || length > kMaxMessage) {
            throw ProtocolError("The NLA message is not correct.");
        }
        contents = {reader.take(length), length};
    } catch (const ServerClosedError&) {
        // Some servers only close the connection.
        throw AuthenticationError("The server did not accept the user name or the password.");
    }

    Request request;
    PduReader items(contents);
    while (items.left() > 0) {
        const int number = items.rest()[0] - static_cast<int>(DerTag::Context);
        PduReader item = readDer(items, contextTag(number));
        /** Read an item with bytes. */
        const auto readBytes = [&item] {
            const ByteView data = readDer(item, DerTag::OctetString).rest();
            return Bytes(data.begin(), data.end());
        };
        if (number == 0) request.version = readDerNumber(item);
        if (number == 1) {
            PduReader list = readDer(item, DerTag::Sequence);
            PduReader first = readDer(list, DerTag::Sequence);
            item = readDer(first, contextTag(0));
            request.token = readBytes();
        }
        if (number == 3) request.keyProof = readBytes();
        if (number == 4) request.error = readDerNumber(item);
    }
    return request;
}

/**
 * Stop if the server sent an error.
 * @param status  The NTSTATUS code, or 0.
 */
void checkStatus(std::uint32_t status) {
    struct Known {
        std::uint32_t code;
        const char* message;
    };
    constexpr Known kKnown[] = {
        {0xC000006D, "The server did not accept the user name or the password."},
        {0xC000006A, "The server did not accept the user name or the password."},
        {0xC0000064, "The server did not accept the user name or the password."},
        {0xC0000022, "The server did not permit the access."},
        {0xC000006E, "The server does not permit this account, for example without a password."},
        {0xC000006F, "The server does not permit the sign-in at this time."},
        {0xC0000071, "The password is too old. Change it on the server."},
        {0xC0000224, "You must change the password on the server before you can connect."},
        {0xC0000072, "The account is disabled."},
        {0xC0000193, "The account is too old."},
        {0xC0000234, "The account is locked."},
        {0xC000015B, "The account has no permission for remote connections."},
    };
    if (status == 0) return;
    for (const Known& known : kKnown) {
        if (known.code == status) throw AuthenticationError(known.message);
    }
    PduWriter bytes;
    bytes.u32(status);
    std::string code;
    for (const std::uint8_t byte : bytes.data()) {
        code += "0123456789ABCDEF"[byte >> 4];
        code += "0123456789ABCDEF"[byte & 15];
    }
    throw AuthenticationError("The server did not accept the sign-in (code 0x" + code + ").");
}

/**
 * Get the key bytes that the two sides compare.
 * @param info  The SubjectPublicKeyInfo.
 */
ByteView keyBytes(ByteView info) {
    PduReader in(info);
    PduReader items = readDer(in, DerTag::Sequence);
    static_cast<void>(readDer(items, DerTag::Sequence));  // The algorithm.
    PduReader bits = readDer(items, DerTag::BitString);
    bits.skip(1);  // The number of bits that the last byte does not use.
    return bits.rest();
}

/** The texts that make the proofs of the two sides different. */
constexpr std::string_view kClientProof = "CredSSP Client-To-Server Binding Hash";
constexpr std::string_view kServerProof = "CredSSP Server-To-Client Binding Hash";

/**
 * Make the data that proves the key of the server.
 * @param purpose  kClientProof or kServerProof.
 * @param nonce    The random number of the client.
 * @param key      The key.
 */
Bytes bindingHash(std::string_view purpose, const Nonce& nonce, ByteView key) {
    Bytes data(purpose.size() + 1 + nonce.size() + key.size());  // There is a 0 after the text.
    std::copy(purpose.begin(), purpose.end(), data.begin());
    std::copy(nonce.begin(), nonce.end(), data.end() - std::ssize(key) - std::ssize(nonce));
    std::copy(key.begin(), key.end(), data.end() - std::ssize(key));
    Bytes hash(32);
    std::size_t length = 0;
    tls::useCrypto();
    tls::check(psa_hash_compute(PSA_ALG_SHA_256, data.data(), data.size(), hash.data(),
                                hash.size(), &length),
               "calculate a hash");
    return hash;
}

/**
 * Make the message with the password.
 * @param account  The account.
 */
Bytes describe(const Account& account) {
    /** Make one numbered text. */
    const auto text = [](int number, const Bytes& value) {
        return derItem(contextTag(number), {derItem(DerTag::OctetString, {value})});
    };
    const Bytes password = derItem(DerTag::Sequence, {text(0, account.domain), text(1, account.user),
                                                      text(2, account.password)});
    return derItem(DerTag::Sequence,
                   {derItem(contextTag(0), {derInteger(1)}), text(1, password)});
}

/** Get the time as Windows counts it: in units of 100 ns from the year 1601. */
std::uint64_t windowsTime() {
    constexpr std::uint64_t kFrom1601To1970 = 116444736000000000ULL;
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return kFrom1601To1970 +
           static_cast<std::uint64_t>(
               std::chrono::duration_cast<std::chrono::microseconds>(now).count()) * 10;
}

}  // namespace

void signInWithNla(ByteReader& reader, OutputStream& writer, ByteView publicKey,
                   const Account& account) {
    const ByteView key = keyBytes(publicKey);
    NtlmRandom random{};
    Nonce nonce;
    tls::randomBytes(random.challenge);
    tls::randomBytes(random.sessionKey);
    tls::randomBytes(nonce);
    random.time = windowsTime();
    Ntlm ntlm(random);

    Request request;
    request.token = ntlm.negotiate();
    if (std::getenv("TRY_DELAY")) std::this_thread::sleep_for(std::chrono::milliseconds(500));
    if (!std::getenv("TRY_WAIT")) writer.write(encode(request));

    Request answer = receive(reader);
    std::fprintf(stderr, "trace: answer 1 version %u error %x token %zu\n", answer.version, answer.error, answer.token.size());
    checkStatus(answer.error);
    const bool useNonce = answer.version >= kFirstWithNonce;
    request.token = ntlm.authenticate(answer.token, account);
    if (useNonce) {
        request.nonce.assign(nonce.begin(), nonce.end());
        request.keyProof = ntlm.seal(bindingHash(kClientProof, nonce, key));
    } else {
        request.keyProof = ntlm.seal(key);
    }
    writer.write(encode(request));

    answer = receive(reader);
    std::fprintf(stderr, "trace: answer 2 error %x\n", answer.error);
    checkStatus(answer.error);
    Bytes expected;
    if (useNonce) {
        expected = bindingHash(kServerProof, nonce, key);
    } else {
        expected.assign(key.begin(), key.end());
        if (!expected.empty()) ++expected[0];  // The old proof is the key with this change.
    }
    if (ntlm.unseal(answer.keyProof) != expected) {
        throw EncryptionError("The server did not prove its identity. This can be an attack.");
    }

    Request last;
    last.credentials = ntlm.seal(describe(account));
    writer.write(encode(last));
}

}  // namespace solidvnc::rdp
