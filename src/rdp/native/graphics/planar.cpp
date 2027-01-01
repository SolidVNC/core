// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "planar.h"

#include <cstring>

#include "colors.h"

namespace solidvnc::rdp {
namespace {

/** Stop because of data that is not correct. */
[[noreturn]] void fail() { throw ProtocolError("A planar picture of the RDP server is not correct."); }

/**
 * Decode one plane with run lengths (MS-RDPEGDI 2.2.2.5.1).
 * @param in     The data.
 * @param plane  Receives the values.
 * @param size   The size of the plane.
 */
void expandPlane(PduReader& in, std::uint8_t* plane, Size size) {
    const auto width = static_cast<std::size_t>(size.width);
    for (int y = 0; y < size.height; ++y) {
        std::uint8_t* const row = plane + static_cast<std::size_t>(y) * width;
        const std::uint8_t* const above = y > 0 ? row - width : nullptr;
        std::uint8_t last = 0;  // The value, or the difference from the row above.
        std::size_t x = 0;
        /** Use the last value for some pixels. */
        const auto repeat = [&](std::size_t count) {
            if (!above) {
                std::memset(row + x, last, count);
            } else if (last == 0) {
                std::memcpy(row + x, above + x, count);
            } else {
                for (std::size_t i = x; i < x + count; ++i) {
                    row[i] = static_cast<std::uint8_t>(above[i] + last);
                }
            }
            x += count;
        };
        while (x < width) {
            const std::uint8_t control = in.u8();
            std::size_t run = control & 15;
            std::size_t values = control >> 4;
            if (run == 1 || run == 2) {  // A long run without values.
                run = run * 16 + values;
                values = 0;
            }
            if (run + values == 0 || run + values > width - x) fail();
            for (const std::uint8_t value : in.take(values)) {
                if (!above) {
                    row[x++] = last = value;
                    continue;
                }
                // The lowest bit of a difference is its sign.
                last = static_cast<std::uint8_t>(value >> 1 ^ -(value & 1));
                row[x] = static_cast<std::uint8_t>(above[x] + last);
                ++x;
            }
            repeat(run);
        }
    }
}

}  // namespace

void PlanarDecoder::decode(ByteView data, Size size, std::vector<Pixel>& pixels) {
    constexpr int kLostBits = 0x07;
    constexpr int kHalved = 0x08;
    constexpr int kRunLengths = 0x10;
    constexpr int kNoAlpha = 0x20;
    PduReader in(data);
    const std::uint8_t format = in.u8();
    const int lostBits = format & kLostBits;
    const bool halved = (format & kHalved) != 0;
    if (halved && lostBits == 0) fail();  // Only color differences can have less pixels.
    const Size colors = halved ? Size{(size.width + 1) / 2, (size.height + 1) / 2} : size;
    /** Read one plane, and get its values. */
    const auto read = [&](std::vector<std::uint8_t>& plane, Size planeSize) {
        const auto count = static_cast<std::size_t>(planeSize.area());
        if (!(format & kRunLengths)) return in.take(count).data();
        plane.resize(count);
        expandPlane(in, plane.data(), planeSize);
        return static_cast<const std::uint8_t*>(plane.data());
    };
    if (!(format & kNoAlpha)) read(planes_[0], size);  // The screen has no alpha values.
    std::array<const std::uint8_t*, 3> values;
    for (std::size_t i = 0; i < values.size(); ++i) {
        values[i] = read(planes_[i], i == 0 ? size : colors);
    }
    pixels.resize(static_cast<std::size_t>(size.area()));
    if (lostBits > 0) {
        // Microsoft servers exchange red and blue here, and a client must do the same
        // (MS-RDPEGDI 3.1.9.1.2).
        constexpr bool kSwapped = true;
        mixColors({values[0], values[1], values[2], size.width, colors.width, lostBits, halved,
                   kSwapped},
                  size, pixels);
        return;
    }
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        pixels[i] = Pixel{values[0][i]} << 16 | Pixel{values[1][i]} << 8 | values[2][i];
    }
}

}  // namespace solidvnc::rdp
