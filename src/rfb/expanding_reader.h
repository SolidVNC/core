// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>
#include <span>

#include "solidvnc/base/byte_reader.h"

namespace solidvnc::rfb {

/** One method of decompression. Its data continues from one rectangle to the next. */
class Expander {
public:
    virtual ~Expander() = default;

    /**
     * Decompress some data.
     * @param input   The compressed data. The function removes the bytes that it used.
     * @param output  The destination.
     * @return The number of bytes in the destination. 0 if more input is necessary.
     * @throws ProtocolError  The data is not correct.
     */
    virtual std::size_t expand(std::span<const std::uint8_t>& input,
                               std::span<std::uint8_t> output) = 0;

    /** Forget all of the data before. */
    virtual void reset() = 0;
};

/** Make an expander for a zlib stream. */
std::unique_ptr<Expander> makeZlibExpander();

/**
 * Decompresses one stream that continues from one rectangle to the next.
 *
 * The object decompresses only the data that a decoder reads. Thus a small
 * message from a bad server cannot fill the memory.
 */
class ExpandingReader {
public:
    /**
     * Make a reader.
     * @param expander  The method of decompression.
     */
    explicit ExpandingReader(std::unique_ptr<Expander> expander = makeZlibExpander());
    ~ExpandingReader();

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

    /**
     * Read a length of 32 bits, then decompress that data.
     * @param source  The data from the server.
     * @param body    A function that reads the decompressed data.
     */
    template <class Body>
    void expand(ByteReader& source, Body body) {
        const std::uint32_t length = source.u32();
        body(begin(source, length));
        end();
    }

private:
    class Source;
    std::unique_ptr<Source> source_;
    ByteReader reader_;
};

}  // namespace solidvnc::rfb
