// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The pixel format that a client asks for.
#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/framebuffer.h"

namespace solidvnc::rfb {

/**
 * The sequence of the bytes of one pixel on the network. Byte i is the
 * pixel value after a shift to the right of shifts[i] bits.
 */
struct PixelBytes {
    int count = 4;
    std::array<std::uint8_t, 4> shifts{0, 8, 16, 24};

    /**
     * Write pixels to memory.
     * @param pixels  The values in the format of the client.
     * @param out     The destination. It must have count bytes for each pixel.
     * @return The byte after the last pixel.
     */
    std::uint8_t* store(std::span<const std::uint32_t> pixels, std::uint8_t* out) const;

    /**
     * Add one pixel to a message.
     * @param out    The message.
     * @param pixel  The value in the format of the client.
     */
    void put(ByteWriter& out, std::uint32_t pixel) const {
        for (int i = 0; i < count; ++i) out.u8(static_cast<std::uint8_t>(pixel >> shifts[i]));
    }

    /**
     * Add pixels to a message.
     * @param out     The message.
     * @param pixels  The values in the format of the client.
     */
    void put(ByteWriter& out, std::span<const std::uint32_t> pixels) const {
        store(pixels, out.extend(pixels.size() * static_cast<std::size_t>(count)));
    }
};

/** A pixel format of the protocol (PIXEL_FORMAT in RFC 6143). */
class PixelFormat {
public:
    /** Make the format of the Framebuffer class: 32 bits, little-endian, 0x00RRGGBB. */
    PixelFormat() { update(); }

    /**
     * Read a format.
     * @param reader  The data from the client.
     * @throws ProtocolError     The values are not correct.
     * @throws UnsupportedError  The format has a color map and more than 8 bits.
     */
    static PixelFormat read(ByteReader& reader);

    /**
     * Write the format.
     * @param out  The destination.
     */
    void write(ByteWriter& out) const;

    /**
     * Tell if the client uses a color map. The format then has 3 bits of
     * red, 3 bits of green and 2 bits of blue, and the client must first
     * get writeColorMap().
     */
    bool needsColorMap() const noexcept { return colorMap_; }

    /**
     * Write the message with the color map.
     * @param out  The destination.
     */
    void writeColorMap(ByteWriter& out) const;

    /**
     * Change colors to the values of this format, in their memory.
     * @param pixels  The colors.
     */
    void convert(std::span<std::uint32_t> pixels) const;

    /** Get the bytes of a full pixel (PIXEL). */
    const PixelBytes& full() const noexcept { return full_; }

    /** Get the bytes of a pixel in the ZRLE encoding (CPIXEL). */
    const PixelBytes& compact() const noexcept { return compact_; }

    /** Get the bytes of a pixel in the Tight encoding (TPIXEL). */
    const PixelBytes& tight() const noexcept { return tight_; }

private:
    /** One color part of a pixel. */
    struct Part {
        int max = 255;
        int shift = 0;
    };

    /** Calculate the values that depend on the format. */
    void update();

    int bits_ = 32;
    int depth_ = 24;
    bool bigEndian_ = false;
    bool colorMap_ = false;
    bool native_ = true;  ///< convert() has nothing to do.
    Part red_{255, 16};
    Part green_{255, 8};
    Part blue_{255, 0};
    PixelBytes full_;
    PixelBytes compact_;
    PixelBytes tight_;
    std::array<std::array<std::uint32_t, 256>, 3> tables_{};  ///< The value of each red, green, blue.
};

}  // namespace solidvnc::rfb
