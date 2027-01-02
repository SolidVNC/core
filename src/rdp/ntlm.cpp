// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "ntlm.h"

#include <algorithm>
#include <string_view>

namespace solidvnc::rdp {
namespace {

constexpr std::uint8_t kSignature[] = {'N', 'T', 'L', 'M', 'S', 'S', 'P', 0};
constexpr std::size_t kMacSize = 16;

// The negotiated functions (MS-NLMP 2.2.2.5).
constexpr std::uint32_t kUnicode = 1U << 0;
constexpr std::uint32_t kRequestTarget = 1U << 2;
constexpr std::uint32_t kSign = 1U << 4;
constexpr std::uint32_t kSeal = 1U << 5;
constexpr std::uint32_t kNtlm = 1U << 9;
constexpr std::uint32_t kAlwaysSign = 1U << 15;
constexpr std::uint32_t kExtendedSecurity = 1U << 19;
constexpr std::uint32_t kTargetInfo = 1U << 23;
constexpr std::uint32_t kVersion = 1U << 25;
constexpr std::uint32_t k128Bit = 1U << 29;
constexpr std::uint32_t kKeyExchange = 1U << 30;
/** The functions that SolidVNC must have. An older version of NTLM is not safe. */
constexpr std::uint32_t kNecessary = kUnicode | kSign | kSeal | kExtendedSecurity | k128Bit |
                                     kKeyExchange;
constexpr std::uint32_t kOffered = kNecessary | kRequestTarget | kNtlm | kAlwaysSign |
                                   kTargetInfo | kVersion;
/** Windows 10, and revision 15 of NTLM. */
constexpr std::uint8_t kVersionBytes[] = {10, 0, 0x61, 0x58, 0, 0, 0, 15};

/** The items in the description of the server (MS-NLMP 2.2.2.1). */
enum class TargetItem : std::uint16_t { End = 0, Flags = 6, Time = 7 };
constexpr std::uint32_t kHasMac = 2;  ///< The value of TargetItem::Flags for a message with a MAC.

/**
 * Change a UTF-16 unit to upper case. Windows uses only simple changes here.
 * @param unit  The unit.
 */
char16_t upper(char16_t unit) {
    const auto in = [&](char16_t first, char16_t last) { return unit >= first && unit <= last; };
    if (in(u'a', u'z') || (in(0xE0, 0xFE) && unit != 0xF7) || in(0x3B1, 0x3C1) ||
        in(0x3C3, 0x3CB) || in(0x430, 0x44F)) {
        return static_cast<char16_t>(unit - 0x20);  // Latin, Greek and Cyrillic letters.
    }
    if (unit == 0xFF) return 0x178;
    if (in(0x450, 0x45F)) return static_cast<char16_t>(unit - 0x50);
    // In these areas, the small letter follows its capital letter.
    const bool odd = unit % 2 != 0;
    if ((in(0x100, 0x12F) || in(0x132, 0x137) || in(0x14A, 0x177) || in(0x460, 0x481)) && odd) {
        return static_cast<char16_t>(unit - 1);
    }
    if ((in(0x139, 0x148) || in(0x179, 0x17E)) && !odd) return static_cast<char16_t>(unit - 1);
    return unit;
}

/** Adds a field with its length and position, and puts its data after the header. */
class FieldWriter {
public:
    /**
     * Make a writer.
     * @param headerSize  The position of the data.
     */
    explicit FieldWriter(std::size_t headerSize) : position_(headerSize) {}

    /**
     * Add a field.
     * @param header  The header. The function adds the length and the position.
     * @param data    The data of the field.
     */
    void add(PduWriter& header, ByteView data) {
        const auto length = static_cast<std::uint32_t>(data.size());
        header.le16(length).le16(length).le32(
            static_cast<std::uint32_t>(position_ + data_.size()));
        data_.add(data);
    }

    /** Get the data of all fields. */
    ByteView data() const { return data_.data(); }

private:
    std::size_t position_;
    PduWriter data_;
};

}  // namespace

Hash128 ntlmAccountKey(const Account& account) {
    Bytes name = account.user;
    for (std::size_t i = 0; i + 1 < name.size(); i += 2) {
        const char16_t unit = upper(static_cast<char16_t>(name[i] | name[i + 1] << 8));
        name[i] = static_cast<std::uint8_t>(unit);
        name[i + 1] = static_cast<std::uint8_t>(unit >> 8);
    }
    return hmacMd5(md4(account.password), {name, account.domain});
}

Bytes Ntlm::negotiate() {
    PduWriter out;
    out.add(kSignature).le32(1).le32(kOffered).zeros(16).add(kVersionBytes);
    negotiate_.assign(out.data().begin(), out.data().end());
    return negotiate_;
}

Bytes Ntlm::authenticate(ByteView challenge) {
    PduReader in(challenge);
    const ByteView signature = in.take(sizeof kSignature);
    if (!std::equal(signature.begin(), signature.end(), kSignature) || in.u32() != 2) {
        throw ProtocolError("The sign-in message of the server is not correct.");
    }
    in.skip(8);  // The name of the server.
    const std::uint32_t flags = in.u32() & kOffered;
    if ((flags & kNecessary) != kNecessary) {
        throw UnsupportedError("The server has only an old sign-in method, which is not safe.");
    }
    const ByteView serverChallenge = in.take(8);
    in.skip(8);
    const std::uint16_t infoSize = in.u16();
    in.skip(2);
    PduReader info(challenge);
    info.skip(in.u32());
    info = info.part(infoSize);

    // Copy the description of the server, and tell that our message has a MAC.
    PduWriter target;
    Bytes time;
    while (info.left() > 0) {
        const auto item = static_cast<TargetItem>(info.u16());
        const ByteView value = info.take(info.u16());
        if (item == TargetItem::End) break;
        if (item == TargetItem::Flags) continue;
        if (item == TargetItem::Time && value.size() == 8) time.assign(value.begin(), value.end());
        target.le16(static_cast<std::uint32_t>(item))
            .le16(static_cast<std::uint32_t>(value.size()))
            .add(value);
    }
    const bool hasMac = !time.empty();
    if (hasMac) target.le16(static_cast<std::uint32_t>(TargetItem::Flags)).le16(4).le32(kHasMac);
    target.zeros(4);
    if (!hasMac) {
        PduWriter clock;
        clock.le32(static_cast<std::uint32_t>(random_.time))
            .le32(static_cast<std::uint32_t>(random_.time >> 32));
        time.assign(clock.data().begin(), clock.data().end());
    }

    const Hash128 accountKey = ntlmAccountKey(account_);
    PduWriter proofData;
    proofData.add({1, 1}).zeros(6).add(time).add(random_.challenge).zeros(4).add(target.data());
    proofData.zeros(4);
    const Hash128 proof = hmacMd5(accountKey, {serverChallenge, proofData.data()});
    PduWriter answer;
    answer.add(proof).add(proofData.data());
    PduWriter oldAnswer;  // A server with a clock value does not want it.
    if (hasMac) {
        oldAnswer.zeros(24);
    } else {
        oldAnswer.add(hmacMd5(accountKey, {serverChallenge, random_.challenge}))
            .add(random_.challenge);
    }

    std::array<std::uint8_t, 16> encryptedKey = random_.sessionKey;
    Rc4(hmacMd5(accountKey, {proof})).apply(encryptedKey);

    constexpr std::size_t kHeaderSize = 72 + kMacSize;
    FieldWriter fields(kHeaderSize);
    PduWriter out;
    out.add(kSignature).le32(3);
    fields.add(out, oldAnswer.data());
    fields.add(out, answer.data());
    fields.add(out, account_.domain);
    fields.add(out, account_.user);
    fields.add(out, {});  // The name of this computer.
    fields.add(out, encryptedKey);
    out.le32(flags).add(kVersionBytes);
    const std::size_t macPosition = out.size();
    out.zeros(kMacSize).add(fields.data());
    if (hasMac) {
        const Hash128 mac = hmacMd5(random_.sessionKey, {negotiate_, challenge, out.data()});
        for (std::size_t i = 0; i < mac.size(); ++i) out.setU8(macPosition + i, mac[i]);
    }

    toServer_ = makeDirection("client-to-server");
    toClient_ = makeDirection("server-to-client");
    complete_ = true;
    return {out.data().begin(), out.data().end()};
}

Ntlm::Direction Ntlm::makeDirection(const char* direction) const {
    /** Make a key for one purpose. The 0 at the end of the text is a part of the data. */
    const auto makeKey = [&](const char* purpose) {
        const std::string text = std::string("session key to ") + direction + ' ' + purpose +
                                 " key magic constant";
        return md5({random_.sessionKey,
                    {reinterpret_cast<const std::uint8_t*>(text.c_str()), text.size() + 1}});
    };
    return {makeKey("signing"), Rc4(makeKey("sealing"))};
}

Bytes Ntlm::Direction::sign(ByteView message) {
    PduWriter number;
    number.le32(count++);
    const Hash128 hash = hmacMd5(signKey, {number.data(), message});
    std::array<std::uint8_t, 8> check;
    std::copy_n(hash.begin(), check.size(), check.begin());
    cipher.apply(check);
    PduWriter out;
    out.le32(1).add(check).add(number.data());
    return {out.data().begin(), out.data().end()};
}

Bytes Ntlm::seal(ByteView message) {
    Bytes encrypted(message.begin(), message.end());
    toServer_->cipher.apply(encrypted);
    Bytes out = toServer_->sign(message);
    out.insert(out.end(), encrypted.begin(), encrypted.end());
    return out;
}

Bytes Ntlm::unseal(ByteView message) {
    PduReader in(message);
    const ByteView signature = in.take(kMacSize);
    Bytes data(in.rest().begin(), in.rest().end());
    toClient_->cipher.apply(data);
    const Bytes expected = toClient_->sign(data);
    if (!std::equal(expected.begin(), expected.end(), signature.begin())) {
        throw EncryptionError("The signature of the server is not correct.");
    }
    return data;
}

}  // namespace solidvnc::rdp
