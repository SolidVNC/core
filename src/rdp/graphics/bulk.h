// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <vector>

#include "../pdu.h"

namespace solidvnc::rdp {

/**
 * Decompresses the messages of the graphics pipeline with the method of RDP 8
 * (MS-RDPEGFX 2.2.5). A message can repeat the data of the messages before it.
 */
class BulkDecoder {
public:
    /**
     * Decompress a message.
     * @param message  The message.
     * @return The data. It is correct until the next call.
     * @throws ProtocolError  The data is not correct.
     * @throws LimitError     The data is too large.
     */
    ByteView decode(ByteView message);

private:
    /**
     * Decompress one part of a message.
     * @param in  The part.
     */
    void decodePart(PduReader in);

    /**
     * Decompress data.
     * @param data  The data, with the number of unused bits in its last byte.
     */
    void expand(ByteView data);

    /**
     * Add data to the current part.
     * @param data  The data.
     */
    void add(ByteView data);

    /**
     * Repeat the data before the current position.
     * @param distance  The number of bytes between the old data and the new data.
     * @param count     The number of bytes.
     */
    void repeat(std::size_t distance, std::size_t count);

    Bytes window_;              ///< The data before the current part, and then the part.
    std::size_t start_ = 0;     ///< The start of the current part in the window.
    std::size_t position_ = 0;  ///< The position of the next byte in the window.
    Bytes output_;
};

}  // namespace solidvnc::rdp
