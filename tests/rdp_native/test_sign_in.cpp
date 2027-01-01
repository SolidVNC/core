// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
// The NTLM values are from MS-NLMP 4.2.4. We calculated the license values with
// a different program.
#include <doctest/doctest.h>

#include <string_view>

#include "license.h"
#include "ntlm.h"
#include "old_crypto.h"

using namespace solidvnc;
using namespace solidvnc::rdp;

namespace {

/** Change text to bytes. */
Bytes bytesOf(std::string_view text) { return {text.begin(), text.end()}; }

/** Write bytes as hexadecimal digits. */
std::string hex(ByteView data) {
    std::string text;
    for (const std::uint8_t byte : data) {
        text += "0123456789abcdef"[byte >> 4];
        text += "0123456789abcdef"[byte & 15];
    }
    return text;
}

/** Change hexadecimal digits to bytes. */
Bytes fromHex(std::string_view text) {
    Bytes data;
    for (std::size_t i = 0; i < text.size(); i += 2) {
        data.push_back(static_cast<std::uint8_t>(std::stoi(std::string(text.substr(i, 2)), nullptr, 16)));
    }
    return data;
}

const Account kAccount{toUtf16("Domain"), toUtf16("User"), toUtf16("Password")};

/** Get the random values of the specification. */
NtlmRandom knownRandom() {
    NtlmRandom random{};
    random.challenge.fill(0xAA);
    random.sessionKey.fill(0x55);
    return random;
}

/**
 * Make the challenge of a server.
 * @param flags  The functions of the server.
 * @param time   True to add a clock value.
 */
Bytes makeChallenge(std::uint32_t flags, bool time) {
    PduWriter info;
    info.le16(2).le16(12).add(toUtf16("Domain")).le16(1).le16(12).add(toUtf16("Server"));
    if (time) info.le16(7).le16(8).zeros(8);
    info.zeros(4);
    PduWriter out;
    out.text("NTLMSSP").u8(0);
    out.le32(2).le32(0).le32(0).le32(flags).add(fromHex("0123456789abcdef")).zeros(8);
    const auto size = static_cast<std::uint32_t>(info.size());
    out.le16(size).le16(size).le32(56).zeros(8).add(info.data());
    return {out.data().begin(), out.data().end()};
}

/**
 * Get a field of an NTLM message.
 * @param message   The message.
 * @param position  The position of the length.
 */
Bytes fieldOf(const Bytes& message, std::size_t position) {
    PduReader header(message);
    header.skip(position);
    const std::uint16_t size = header.u16();
    header.skip(2);
    PduReader data(message);
    data.skip(header.u32());
    const ByteView field = data.take(size);
    return {field.begin(), field.end()};
}

constexpr std::uint32_t kServerFlags = 0xE28A8233;

}  // namespace

TEST_CASE("MD4, MD5, HMAC-MD5 and RC4 give the values of their specifications") {
    CHECK(hex(md4({})) == "31d6cfe0d16ae931b73c59d7e0c089c0");
    CHECK(hex(md4(bytesOf("message digest"))) == "d9130a8164549fe818874806e1c7014b");
    const Bytes digits = bytesOf(
        "12345678901234567890123456789012345678901234567890123456789012345678901234567890");
    CHECK(hex(md4(digits)) == "e33b4ddc9c38f2199c3e7b164fcc0536");
    CHECK(hex(md5({})) == "d41d8cd98f00b204e9800998ecf8427e");
    CHECK(hex(md5({digits})) == "57edf4a22be3c955ac49da2e2107b67a");
    CHECK(hex(md5({bytesOf("mess"), bytesOf("age digest")})) == "f96b697d7cb7938d525a2f31aaf161d0");
    CHECK(hex(hmacMd5(bytesOf("Jefe"), {bytesOf("what do ya want "), bytesOf("for nothing?")})) ==
          "750c783e6ab0b503eaa86e310a5db738");
    Bytes text = bytesOf("Plaintext");
    Rc4(bytesOf("Key")).apply(text);
    CHECK(hex(text) == "bbf316e8d940af0ad3");
}

TEST_CASE("NTLM calculates the values of its specification") {
    CHECK(hex(ntlmAccountKey(kAccount)) == "0c868a403bfd7a93a3001ef22ef02e3f");
    Ntlm ntlm(knownRandom());
    CHECK(ntlm.negotiate().size() == 40);
    const Bytes answer = ntlm.authenticate(makeChallenge(kServerFlags, false), kAccount);
    CHECK(hex(fieldOf(answer, 12)) == "86c35097ac9cec102554764a57cccc19aaaaaaaaaaaaaaaa");
    CHECK(hex(fieldOf(answer, 20)).substr(0, 32) == "68cd0ab851e51c96aabc927bebef6a1c");
    CHECK(fieldOf(answer, 36) == kAccount.user);
    CHECK(hex(fieldOf(answer, 52)) == "c5dad2544fc9799094ce1ce90bc9d03e");
    const Bytes sealed = ntlm.seal(toUtf16("Plaintext"));
    CHECK(hex(sealed) ==
          "010000007fb38ec5c55d497600000000"
          "54e50165bf1936dc996020c1811b0f06fb5f");
}

TEST_CASE("NTLM adds a check value if the server has a clock") {
    Ntlm ntlm(knownRandom());
    const Bytes first = ntlm.negotiate();
    const Bytes challenge = makeChallenge(kServerFlags, true);
    Bytes answer = ntlm.authenticate(challenge, kAccount);
    const Bytes mac(answer.begin() + 72, answer.begin() + 88);
    std::fill(answer.begin() + 72, answer.begin() + 88, std::uint8_t{0});
    CHECK(hex(mac) == hex(hmacMd5(knownRandom().sessionKey, {first, challenge, answer})));
    CHECK(fieldOf(answer, 12) == Bytes(24));
}

TEST_CASE("NTLM refuses a weak server and a false signature") {
    Ntlm ntlm(knownRandom());
    ntlm.negotiate();
    CHECK_THROWS_AS(ntlm.authenticate(makeChallenge(kServerFlags & ~(1U << 19), false), kAccount),
                    UnsupportedError);
    CHECK_THROWS_AS(ntlm.authenticate(bytesOf("NTLMSSP"), kAccount), ProtocolError);
    ntlm.authenticate(makeChallenge(kServerFlags, false), kAccount);
    CHECK_THROWS_AS(ntlm.unseal(Bytes(20)), EncryptionError);
    CHECK_THROWS_AS(ntlm.unseal(Bytes(3)), ProtocolError);
}

TEST_CASE("The account key uses the capital letters of the user name") {
    const auto key = [](std::string_view name) {
        return ntlmAccountKey({{}, toUtf16(name), toUtf16("x")});
    };
    CHECK(key("jos\u00E9\u0161") == key("JOS\u00C9\u0160"));
    CHECK(key("\u03B1\u0434\u0451") == key("\u0391\u0414\u0401"));
    CHECK(key("a1_\u00DF") != key("b1_\u00DF"));
}

TEST_CASE("The client gets a license from a server") {
    const Bytes modulus = fromHex(
        "cb0c14c9d3f97a2465c230f030d4817c675c0761f84bb7a529eb9b58db6da819b0be0bce9b7c8debab08d297"
        "fd0c2cb59853ef2726e0893aaad163cb13a0d5b6bb42b7b40cbaff4ebde728cf4bde5cca3d45da3bb424c1d5"
        "aa512e79d228e6f33dbc08b87118df2f9a95a55d8d654b052f2be15950ae94b5c544e64ccd2b0a51b3");
    LicenseRandom random;
    for (std::size_t i = 0; i < 32; ++i) random.client[i] = static_cast<std::uint8_t>(i);
    for (std::size_t i = 0; i < 48; ++i) random.secret[i] = static_cast<std::uint8_t>(100 + i);
    CHECK(hex(md5({rsaEncrypt({modulus, 65537}, random.secret)})) ==
          "84a83ade489f0919261c90ba12a7063d");

    PduWriter key;
    key.le32(0x31415352).le32(static_cast<std::uint32_t>(modulus.size() + 8)).le32(0).le32(0);
    key.le32(65537).add(modulus).zeros(8);
    PduWriter certificate;
    certificate.le32(1).le32(1).le32(1).le16(6).le16(static_cast<std::uint32_t>(key.size()));
    certificate.add(key.data());
    PduWriter request;
    request.add({1, 3, 0, 0});
    for (std::uint8_t i = 200; i < 232; ++i) request.u8(i);
    request.le32(0x60000).le32(2).zeros(2).le32(4).zeros(4).le16(13).le16(4).le32(1);
    request.le16(3).le16(static_cast<std::uint32_t>(certificate.size())).add(certificate.data());
    request.le32(0);

    License license("sam", "test-pc", random);
    const Bytes wanted = license.answer(request.data());
    REQUIRE(wanted.size() > 4);
    CHECK(wanted[0] == 0x13);
    CHECK(wanted.size() == (wanted[2] | wanted[3] << 8));
    CHECK_FALSE(license.complete());

    PduWriter challenge;
    challenge.add({2, 3, 0, 0}).le32(0).le16(9).le16(10).add(fromHex("afd0b75bd92e99231569"));
    challenge.add(fromHex("8c2766cd6e843172d85d465286f4b46a"));
    CHECK(hex(license.answer(challenge.data())) ==
          "1503420009001200fbd1f25a892ec72341699717020235cb42bf09001400fbd1f25f7dca40429ef6693cc195"
          "fb5977ea448f88776e13111b48bb3c165417843ca21b");
    CHECK(license.answer(Bytes{3, 3, 4, 0}).empty());
    CHECK(license.complete());
}

TEST_CASE("The client reports a refused license") {
    License license("sam", "pc", {});
    CHECK_THROWS_AS(license.answer(PduWriter().add({0xFF, 3, 16, 0}).le32(6).data()), RefusedError);
    CHECK_THROWS_AS(license.answer(PduWriter().add({2, 3, 16, 0}).zeros(30).data()), ProtocolError);
    CHECK_THROWS_AS(rsaEncrypt({Bytes(4, 1), 3}, Bytes(48)), ProtocolError);
}
