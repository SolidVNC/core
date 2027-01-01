// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/framebuffer.h"
#include "solidvnc/video/video_codec.h"
#include "zstd_codec.h"

namespace solidvnc::rfb {

/** Reads the rectangles of one encoding. */
class Decoder {
public:
    virtual ~Decoder() = default;

    /** Get the encoding number. */
    virtual std::int32_t encoding() const noexcept = 0;

    /**
     * Read one rectangle and draw it.
     * @param reader   The data from the server.
     * @param area     The rectangle. It has a minimum of one pixel and fits in the picture.
     * @param picture  The picture.
     * @throws ProtocolError  The data is not correct.
     */
    virtual void decode(ByteReader& reader, const Rect& area, Framebuffer& picture) = 0;

    /**
     * Tell if the client can use the encoding. If the result becomes false,
     * the decoder ignores its data, and the picture needs a full update.
     */
    virtual bool usable() const noexcept { return true; }
};

/**
 * Supplies the encoding number of a decoder.
 * @tparam Number  The encoding number.
 */
template <std::int32_t Number>
class DecoderFor : public Decoder {
public:
    std::int32_t encoding() const noexcept final { return Number; }
};

/**
 * Make one decoder for each known encoding, with the best one first.
 * @param windowLog  The largest zstd window, as a power of 2. 0 is for no zstd.
 */
std::vector<std::unique_ptr<Decoder>> makeDecoders(int windowLog = kDefaultWindowLog);

/**
 * Make the decoder for the Open H.264 encoding.
 * @param codec  The functions of the computer. They must exist longer than the decoder.
 */
std::unique_ptr<Decoder> makeVideoDecoder(const video::VideoCodec& codec);

}  // namespace solidvnc::rfb
