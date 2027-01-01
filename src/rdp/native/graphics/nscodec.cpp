// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "nscodec.h"

#include "colors.h"

namespace solidvnc::rdp {
namespace {

/** Stop because of data that is not correct. */
[[noreturn]] void fail() { throw ProtocolError("An NSCodec picture of the RDP server is not correct."); }

/**
 * Read one plane (MS-RDPNSC 2.2.2.1).
 * @param in     The data of the plane.
 * @param plane  Receives the values. It has the correct size.
 */
void readPlane(PduReader in, std::vector<std::uint8_t>& plane) {
    constexpr std::size_t kPlainEnd = 4;  // The last bytes have no compression.
    if (in.left() == 0) {
        std::fill(plane.begin(), plane.end(), std::uint8_t{0xFF});
        return;
    }
    std::size_t position = 0;
    if (in.left() < plane.size()) {
        if (plane.size() < kPlainEnd) fail();
        const std::size_t end = plane.size() - kPlainEnd;
        while (position < end) {
            const std::uint8_t value = in.u8();
            std::size_t count = 1;
            // Two equal bytes start a run, if there is space for two.
            if (position + 1 < end && in.left() > 0 && in.rest().front() == value) {
                in.skip(1);
                count = in.u8();
                count = count == 0xFF ? in.u32() : count + 2;
            }
            if (count > end - position) fail();
            std::fill_n(plane.begin() + static_cast<std::ptrdiff_t>(position), count, value);
            position += count;
        }
    }
    const ByteView rest = in.take(plane.size() - position);
    std::copy(rest.begin(), rest.end(), plane.begin() + static_cast<std::ptrdiff_t>(position));
}

}  // namespace

const std::vector<Pixel>& NsCodecDecoder::decode(ByteView data, Size size) {
    constexpr int kMaxLostBits = 7;
    PduReader in(data);
    std::array<std::size_t, 3> lengths;
    for (std::size_t& length : lengths) length = in.u32();
    in.skip(4);  // The size of the alpha plane. The screen has no alpha values.
    ColorPlanes planes;
    planes.lostBits = in.u8();
    planes.halved = in.u8() != 0;
    in.skip(2);
    if (planes.lostBits < 1 || planes.lostBits > kMaxLostBits) fail();
    planes.brightStride = planes.halved ? (size.width + 7) / 8 * 8 : size.width;
    planes.colorStride = planes.halved ? planes.brightStride / 2 : size.width;
    const int colorRows = planes.halved ? (size.height + 1) / 2 : size.height;
    for (std::size_t i = 0; i < planes_.size(); ++i) {
        const Size plane = i == 0 ? Size{planes.brightStride, size.height}
                                  : Size{planes.colorStride, colorRows};
        planes_[i].resize(static_cast<std::size_t>(plane.area()));
        readPlane(in.part(lengths[i]), planes_[i]);
    }
    planes.bright = planes_[0].data();
    planes.orange = planes_[1].data();
    planes.green = planes_[2].data();
    pixels_.resize(static_cast<std::size_t>(size.area()));
    mixColors(planes, size, pixels_);
    return pixels_;
}

}  // namespace solidvnc::rdp
