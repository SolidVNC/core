// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <vector>

#include "../pdu.h"
#include "solidvnc/base/framebuffer.h"

namespace solidvnc::rdp {

/** Decodes the planar method, which has the colors one after the other (MS-RDPEGDI 2.2.2.5.1). */
class PlanarDecoder {
public:
    /**
     * Decode a picture.
     * @param data    The data.
     * @param size    The size of the picture.
     * @param pixels  Receives the pixels, in the sequence of the data.
     * @throws ProtocolError  The data is not correct.
     */
    void decode(ByteView data, Size size, std::vector<Pixel>& pixels);

private:
    std::array<std::vector<std::uint8_t>, 3> planes_;  ///< The planes without compression.
};

}  // namespace solidvnc::rdp
