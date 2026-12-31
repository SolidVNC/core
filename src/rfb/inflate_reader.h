// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>

#include "solidvnc/base/byte_reader.h"

namespace solidvnc::rfb {

/**
 * Decompresses a zlib stream that continues from one rectangle to the next.
 *
 * The object decompresses only the data that a decoder reads. Thus a small
 * message from a bad server cannot fill the memory.
 */
class InflateReader {
public:
    InflateReader();
    ~InflateReader();

    /**
     * Start to read the data of one rectangle.
     * @param source  The compressed data.
     * @param length  The number of compressed bytes.
     * @return The reader of the decompressed data.
     */
    ByteReader& begin(ByteReader& source, std::uint32_t length);

    /**
     * Read the end of the compressed data.
     * @throws ProtocolError  There is more data than the decoder used.
     */
    void end();

    /** Forget the data of all of the rectangles before. */
    void reset();

private:
    class Source;
    std::unique_ptr<Source> source_;
    ByteReader reader_;
};

/** A mixin for the decoders that have one zlib stream with a length before the data. */
class WithInflate {
protected:
    /**
     * Read the length, then decompress one rectangle.
     * @param reader  The data from the server.
     * @param body    A function that reads the decompressed data.
     */
    template <class Body>
    void inflate(ByteReader& reader, Body body) {
        const std::uint32_t length = reader.u32();
        body(inflater_.begin(reader, length));
        inflater_.end();
    }

private:
    InflateReader inflater_;
};

}  // namespace solidvnc::rfb
