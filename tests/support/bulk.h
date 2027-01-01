// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <unordered_map>

#include "pdu.h"

namespace solidvnc::test {

/** Compresses messages with the method of RDP 8, for the tests of rdp::BulkDecoder. */
class BulkEncoder {
public:
    /**
     * Compress a message.
     * @param message   The message.
     * @param partSize  The maximum size of a part. The largest permitted value is 65535.
     */
    rdp::Bytes encode(rdp::ByteView message, std::size_t partSize = 65535);

private:
    /**
     * Compress a part of a message.
     * @param part  The part.
     */
    rdp::Bytes encodePart(rdp::ByteView part);

    rdp::Bytes history_;
    std::unordered_map<std::uint32_t, std::size_t> places_;  ///< The last place of 4 bytes.
};

}  // namespace solidvnc::test
