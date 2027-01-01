// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "der.h"

namespace solidvnc::rdp {
namespace {

/**
 * Make the bytes of a type.
 * @param tag  The type.
 */
Bytes tagBytes(DerTag tag) {
    const auto value = static_cast<std::uint16_t>(tag);
    if (value < 0x100) return {static_cast<std::uint8_t>(value)};
    return {static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)};
}

}  // namespace

Bytes derItem(DerTag tag, std::initializer_list<ByteView> parts) {
    std::size_t length = 0;
    for (const ByteView part : parts) length += part.size();
    PduWriter out;
    out.add(tagBytes(tag));
    if (length < 0x80) {
        out.u8(static_cast<std::uint8_t>(length));
    } else if (length < 0x100) {
        out.u8(0x81).u8(static_cast<std::uint8_t>(length));
    } else {
        out.u8(0x82).u16(static_cast<std::uint16_t>(length));
    }
    for (const ByteView part : parts) out.add(part);
    return {out.data().begin(), out.data().end()};
}

Bytes derInteger(std::uint32_t value) {
    Bytes bytes;
    for (int shift = 24; shift >= 0; shift -= 8) {
        const auto byte = static_cast<std::uint8_t>(value >> shift);
        if (!bytes.empty() || byte != 0 || shift == 0) bytes.push_back(byte);
    }
    // The first bit is the sign.
    if (bytes[0] & 0x80) bytes.insert(bytes.begin(), 0);
    return derItem(DerTag::Integer, {bytes});
}

bool nextIs(const PduReader& in, DerTag tag) {
    const Bytes expected = tagBytes(tag);
    return in.left() >= expected.size() &&
           std::equal(expected.begin(), expected.end(), in.rest().begin());
}

PduReader readDer(PduReader& in, DerTag tag) {
    if (!nextIs(in, tag)) throw ProtocolError("The RDP server sent an item that is not correct.");
    in.skip(tagBytes(tag).size());
    std::size_t length = in.u8();
    if (length & 0x80) {
        int count = static_cast<int>(length & 0x7F);
        if (count < 1 || count > 4) throw ProtocolError("The RDP server sent an incorrect length.");
        for (length = 0; count > 0; --count) length = length << 8 | in.u8();
    }
    return in.part(length);
}

std::uint32_t readDerNumber(PduReader& in, DerTag tag) {
    PduReader item = readDer(in, tag);
    if (item.left() < 1 || item.left() > 5) {
        throw ProtocolError("The RDP server sent an incorrect number.");
    }
    std::uint32_t value = 0;
    while (item.left() > 0) value = value << 8 | item.u8();
    return value;
}

}  // namespace solidvnc::rdp
