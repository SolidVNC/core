// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The type-length-value items of ASN.1. The handshake of RDP and the NLA
// sign-in use them.
#pragma once

#include <cstdint>
#include <initializer_list>

#include "pdu.h"

namespace solidvnc::rdp {

/** The types of the items. A type above 0xFF has two bytes. */
enum class DerTag : std::uint16_t {
    Boolean = 0x01,
    Integer = 0x02,
    BitString = 0x03,
    OctetString = 0x04,
    Enumerated = 0x0A,
    Sequence = 0x30,
    Context = 0xA0,  ///< Item 0 of a sequence. Use contextTag() for the next ones.
    ConnectInitial = 0x7F65,
    ConnectResponse = 0x7F66,
};

/**
 * Get the type of a numbered item in a sequence.
 * @param number  The number.
 */
constexpr DerTag contextTag(int number) {
    return static_cast<DerTag>(static_cast<int>(DerTag::Context) + number);
}

/**
 * Make an item.
 * @param tag    The type.
 * @param parts  The contents.
 */
Bytes derItem(DerTag tag, std::initializer_list<ByteView> parts);

/**
 * Make a number.
 * @param value  The number.
 */
Bytes derInteger(std::uint32_t value);

/**
 * Tell if the next item has a type.
 * @param in   The message. Its position does not change.
 * @param tag  The type.
 */
bool nextIs(const PduReader& in, DerTag tag);

/**
 * Read an item.
 * @param in   The message.
 * @param tag  The type that the item must have.
 * @return The contents.
 */
PduReader readDer(PduReader& in, DerTag tag);

/**
 * Read a number.
 * @param in   The message.
 * @param tag  The type: Integer or Enumerated.
 */
std::uint32_t readDerNumber(PduReader& in, DerTag tag = DerTag::Integer);

}  // namespace solidvnc::rdp
