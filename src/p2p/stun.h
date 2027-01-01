// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The messages of STUN (RFC 8489), TURN (RFC 8656) and ICE (RFC 8445).
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "address.h"

namespace solidvnc::p2p {

/** The number that joins an answer to its request. */
using TransactionId = std::array<std::uint8_t, 12>;

/** What a STUN message does. */
enum class StunMethod : std::uint16_t {
    Binding = 1,
    Allocate = 3,
    Refresh = 4,
    Data = 7,
    ChannelBind = 9,
};

/** The kind of a STUN message. */
enum class StunClass : std::uint16_t { Request = 0x000, Indication = 0x010, Success = 0x100, Error = 0x110 };

/** The attributes of a STUN message. */
enum class StunAttribute : std::uint16_t {
    MappedAddress = 0x0001,
    UserName = 0x0006,
    Integrity = 0x0008,
    ErrorCode = 0x0009,
    ChannelNumber = 0x000C,
    Lifetime = 0x000D,
    PeerAddress = 0x0012,
    Data = 0x0013,
    Realm = 0x0014,
    Nonce = 0x0015,
    RelayedAddress = 0x0016,
    AddressFamily = 0x0017,
    Transport = 0x0019,
    XorMappedAddress = 0x0020,
    Priority = 0x0024,
    UseCandidate = 0x0025,
    Fingerprint = 0x8028,
};

/** One message. */
class StunMessage {
public:
    /**
     * Start a message.
     * @param theMethod  The method.
     * @param theKind    The kind.
     * @param number     The number. Use randomId() for a request.
     */
    StunMessage(StunMethod theMethod, StunClass theKind, const TransactionId& number)
        : method(theMethod), kind(theKind), id(number) {}

    /** Get a new random number for a request. */
    static TransactionId randomId();

    /**
     * Read a message.
     * @param packet  The packet.
     * @return The message, or nothing if the packet is not a correct message.
     */
    static std::optional<StunMessage> parse(ByteView packet);

    /**
     * Add an attribute.
     * @param type   The type.
     * @param value  The value.
     */
    StunMessage& add(StunAttribute type, ByteView value);
    StunMessage& add(StunAttribute type, std::string_view text);

    /**
     * Add an attribute with a number.
     * @param type   The type.
     * @param value  The number.
     */
    StunMessage& addNumber(StunAttribute type, std::uint32_t value);

    /**
     * Add an attribute with an address in the XOR format.
     * @param type     The type.
     * @param address  The address.
     */
    StunMessage& addAddress(StunAttribute type, const Address& address);

    /**
     * Find an attribute.
     * @param type  The type.
     * @return The value, or nothing.
     */
    std::optional<ByteView> find(StunAttribute type) const;

    /**
     * Get an attribute as a text.
     * @param type  The type.
     * @return The text. It is empty if there is no such attribute.
     */
    std::string text(StunAttribute type) const;

    /**
     * Get an attribute with a number of 4 bytes.
     * @param type  The type.
     */
    std::optional<std::uint32_t> number(StunAttribute type) const;

    /**
     * Get an attribute with an address.
     * @param type  The type. Only MappedAddress does not have the XOR format.
     */
    std::optional<Address> address(StunAttribute type) const;

    /** Get the number of the error, or 0. */
    int errorCode() const;

    /**
     * Make the packet.
     * @param key  The key for the integrity attribute. It is empty for a message without it.
     */
    Bytes encode(ByteView key = {}) const;

    /**
     * Examine the integrity attribute of a message from parse().
     * @param key  The key.
     */
    bool verify(ByteView key) const;

    StunMethod method;
    StunClass kind;
    TransactionId id;

private:
    std::vector<std::pair<std::uint16_t, Bytes>> attributes_;
    Bytes signed_;  ///< The data that the integrity attribute protects.
};

/**
 * Tell if a packet looks like a STUN message.
 * @param packet  The packet.
 */
bool isStun(ByteView packet);

/**
 * Get the key for a user of a TURN server.
 * @param user      The name.
 * @param realm     The realm of the server.
 * @param password  The password.
 */
Bytes turnKey(std::string_view user, std::string_view realm, std::string_view password);

/**
 * Get the bytes of a text.
 * @param text  The text. It must exist longer than the result.
 */
inline ByteView viewOf(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

}  // namespace solidvnc::p2p
