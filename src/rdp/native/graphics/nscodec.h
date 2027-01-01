// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <vector>

#include "../pdu.h"
#include "solidvnc/base/framebuffer.h"

namespace solidvnc::rdp {

/** Decodes NSCodec (MS-RDPNSC), which ClearCodec uses for photos. */
class NsCodecDecoder {
public:
    /**
     * Decode a picture.
     * @param data  The data.
     * @param size  The size of the picture.
     * @return The pixels. They are correct until the next call.
     * @throws ProtocolError  The data is not correct.
     */
    const std::vector<Pixel>& decode(ByteView data, Size size);

private:
    std::array<std::vector<std::uint8_t>, 3> planes_;
    std::vector<Pixel> pixels_;
};

}  // namespace solidvnc::rdp
