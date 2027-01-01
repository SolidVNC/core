// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "stun.h"

#include <algorithm>

#include "crypto.h"
#include "solidvnc/base/error.h"

namespace solidvnc::p2p {
namespace {

constexpr std::uint32_t kCookie = 0x2112A442;
constexpr std::size_t kHeader = 20;
constexpr std::size_t kAttributeHeader = 4;
constexpr std::size_t kIntegritySize = 20;
constexpr std::size_t kFingerprintSize = 4;
constexpr std::uint32_t kFingerprintMask = 0x5354554E;

/**
 * Add a number with the largest byte first.
 * @param out    The destination.
 * @param value  The number.
 * @param size   The number of bytes.
 */
void put(Bytes& out, std::uint32_t value, int size) {
    for (int i = size; i-- > 0;) out.push_back(static_cast<std::uint8_t>(value >> 8 * i));
}

/**
 * Read a number with the largest byte first.
 * @param data  The bytes of the number.
 */
std::uint32_t get(ByteView data) {
    std::uint32_t value = 0;
    for (const std::uint8_t byte : data) value = value << 8 | byte;
    return value;
}

/**
 * Get the checksum of zlib and Ethernet.
 * @param data  The data.
 */
std::uint32_t crc32(ByteView data) {
    std::uint32_t value = 0xFFFFFFFF;
    for (const std::uint8_t byte : data) {
        value ^= byte;
        for (int i = 0; i < 8; ++i) value = value >> 1 ^ ((value & 1) != 0 ? 0xEDB88320 : 0);
    }
    return ~value;
}

/**
 * Get the HMAC-SHA-1 value of a message.
 * @param key   The key.
 * @param data  The data.
 */
std::array<std::uint8_t, kIntegritySize> hmac(ByteView key, ByteView data) {
    tls::useCrypto();
    std::array<std::uint8_t, kIntegritySize> result{};
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&attributes, PSA_ALG_HMAC(PSA_ALG_SHA_1));
    psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
    psa_key_id_t id = PSA_KEY_ID_NULL;
    std::size_t size = 0;
    psa_status_t status = psa_import_key(&attributes, key.data(), key.size(), &id);
    if (status == PSA_SUCCESS) {
        status = psa_mac_compute(id, PSA_ALG_HMAC(PSA_ALG_SHA_1), data.data(), data.size(), result.data(),
                                 result.size(), &size);
        psa_destroy_key(id);
    }
    tls::check(status, "sign a network message");
    return result;
}

/**
 * Change an address to the XOR format or back.
 * @param address  The address.
 * @param id       The number of the message.
 */
Address mix(Address address, const TransactionId& id) {
    address.port ^= static_cast<std::uint16_t>(kCookie >> 16);
    for (std::size_t i = 0; i < address.bytes().size(); ++i) {
        address.ip[i] ^= i < 4 ? static_cast<std::uint8_t>(kCookie >> 8 * (3 - i)) : id[i - 4];
    }
    return address;
}

}  // namespace

TransactionId StunMessage::randomId() {
    tls::useCrypto();
    TransactionId number;
    tls::check(psa_generate_random(number.data(), number.size()), "make a random number");
    return number;
}

bool isStun(ByteView packet) {
    return packet.size() >= kHeader && packet[0] < 0x40 && get(packet.subspan(4, 4)) == kCookie;
}

std::optional<StunMessage> StunMessage::parse(ByteView packet) {
    if (!isStun(packet)) return std::nullopt;
    const std::uint32_t type = get(packet.first(2));
    const std::size_t size = get(packet.subspan(2, 2));
    if (size + kHeader != packet.size() || size % 4 != 0) return std::nullopt;
    // The two bits of the kind are between the bits of the method.
    const std::uint32_t bits = (type & 0xF) | (type & 0xE0) >> 1 | (type & 0x3E00) >> 2;
    TransactionId number;
    std::copy_n(packet.begin() + 8, number.size(), number.begin());
    StunMessage message(static_cast<StunMethod>(bits), static_cast<StunClass>(type & 0x110), number);

    for (std::size_t at = kHeader; at < packet.size();) {
        const auto name = static_cast<std::uint16_t>(get(packet.subspan(at, 2)));
        const std::size_t length = get(packet.subspan(at + 2, 2));
        const std::size_t next = at + kAttributeHeader + (length + 3) / 4 * 4;
        if (next > packet.size()) return std::nullopt;
        const ByteView value = packet.subspan(at + kAttributeHeader, length);
        if (name == static_cast<std::uint16_t>(StunAttribute::Fingerprint)) {
            // This is the last attribute, and its checksum has the data before it.
            if (length != kFingerprintSize || next != packet.size() ||
                get(value) != (crc32(packet.first(at)) ^ kFingerprintMask)) {
                return std::nullopt;
            }
            break;
        }
        // An attacker can add attributes after the integrity value. Ignore them.
        if (message.signed_.empty()) message.attributes_.emplace_back(name, Bytes(value.begin(), value.end()));
        if (name == static_cast<std::uint16_t>(StunAttribute::Integrity) && message.signed_.empty()) {
            // The length in the header must be the one at the time of the calculation.
            message.signed_.assign(packet.begin(), packet.begin() + static_cast<std::ptrdiff_t>(at));
            message.signed_[2] = static_cast<std::uint8_t>((next - kHeader) >> 8);
            message.signed_[3] = static_cast<std::uint8_t>(next - kHeader);
        }
        at = next;
    }
    return message;
}

StunMessage& StunMessage::add(StunAttribute type, ByteView value) {
    attributes_.emplace_back(static_cast<std::uint16_t>(type), Bytes(value.begin(), value.end()));
    return *this;
}

StunMessage& StunMessage::add(StunAttribute type, std::string_view text) { return add(type, viewOf(text)); }

StunMessage& StunMessage::addNumber(StunAttribute type, std::uint32_t value) {
    Bytes bytes;
    put(bytes, value, 4);
    return add(type, bytes);
}

StunMessage& StunMessage::addAddress(StunAttribute type, const Address& address) {
    const Address mixed = mix(address, id);
    Bytes bytes{0, static_cast<std::uint8_t>(address.isV6 ? 2 : 1)};
    put(bytes, mixed.port, 2);
    bytes.insert(bytes.end(), mixed.bytes().begin(), mixed.bytes().end());
    return add(type, bytes);
}

std::optional<ByteView> StunMessage::find(StunAttribute type) const {
    const auto found = std::ranges::find(attributes_, static_cast<std::uint16_t>(type),
                                         &std::pair<std::uint16_t, Bytes>::first);
    if (found == attributes_.end()) return std::nullopt;
    return found->second;
}

std::string StunMessage::text(StunAttribute type) const {
    const auto value = find(type);
    return value ? std::string(value->begin(), value->end()) : std::string();
}

std::optional<std::uint32_t> StunMessage::number(StunAttribute type) const {
    const auto value = find(type);
    if (!value || value->size() != 4) return std::nullopt;
    return get(*value);
}

std::optional<Address> StunMessage::address(StunAttribute type) const {
    const auto value = find(type);
    if (!value || value->size() < 4) return std::nullopt;
    Address address;
    address.isV6 = (*value)[1] == 2;
    if (value->size() != 4 + address.bytes().size()) return std::nullopt;
    address.port = static_cast<std::uint16_t>(get(value->subspan(2, 2)));
    std::ranges::copy(value->subspan(4), address.ip.begin());
    return type == StunAttribute::MappedAddress ? address : mix(address, id);
}

int StunMessage::errorCode() const {
    const auto value = find(StunAttribute::ErrorCode);
    return kind == StunClass::Error && value && value->size() >= 4 ? ((*value)[2] & 7) * 100 + (*value)[3] : 0;
}

Bytes StunMessage::encode(ByteView key) const {
    const auto bits = static_cast<std::uint32_t>(method);
    Bytes packet;
    put(packet, (bits & 0xF) | (bits & 0x70) << 1 | (bits & 0xF80) << 2 | static_cast<std::uint32_t>(kind), 2);
    put(packet, 0, 2);
    put(packet, kCookie, 4);
    packet.insert(packet.end(), id.begin(), id.end());
    const auto append = [&](StunAttribute type, ByteView value) {
        put(packet, static_cast<std::uint32_t>(type), 2);
        put(packet, static_cast<std::uint32_t>(value.size()), 2);
        packet.insert(packet.end(), value.begin(), value.end());
        packet.resize((packet.size() + 3) / 4 * 4);
    };
    // The length already contains the next attribute when the sender calculates it.
    const auto setLength = [&](std::size_t next) {
        const std::size_t size = packet.size() - kHeader + next;
        packet[2] = static_cast<std::uint8_t>(size >> 8);
        packet[3] = static_cast<std::uint8_t>(size);
    };
    for (const auto& [type, value] : attributes_) append(static_cast<StunAttribute>(type), value);
    if (!key.empty()) {
        setLength(kAttributeHeader + kIntegritySize);
        append(StunAttribute::Integrity, hmac(key, packet));
    }
    setLength(kAttributeHeader + kFingerprintSize);
    Bytes checksum;
    put(checksum, crc32(packet) ^ kFingerprintMask, 4);
    append(StunAttribute::Fingerprint, checksum);
    return packet;
}

bool StunMessage::verify(ByteView key) const {
    const auto value = find(StunAttribute::Integrity);
    if (!value || value->size() != kIntegritySize || key.empty()) return false;
    const auto expected = hmac(key, signed_);
    // The time must not show how many bytes are correct.
    std::uint8_t difference = 0;
    for (std::size_t i = 0; i < kIntegritySize; ++i) difference |= static_cast<std::uint8_t>(expected[i] ^ (*value)[i]);
    return difference == 0;
}

Bytes turnKey(std::string_view user, std::string_view realm, std::string_view password) {
    tls::useCrypto();
    std::string text(user);
    text.append(":").append(realm).append(":").append(password);
    Bytes key(16);
    std::size_t size = 0;
    tls::check(psa_hash_compute(PSA_ALG_MD5, viewOf(text).data(), text.size(), key.data(), key.size(), &size),
               "make the key for the relay server");
    return key;
}

}  // namespace solidvnc::p2p
