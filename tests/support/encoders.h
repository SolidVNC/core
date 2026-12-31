// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/framebuffer.h"

namespace solidvnc::test {

/**
 * Makes test data for one encoding.
 *
 * These encoders are simple. They use all of the options of an encoding,
 * and they do not look for the smallest result.
 */
class Encoder {
public:
    virtual ~Encoder() = default;

    /** Get the encoding number. */
    virtual std::int32_t encoding() const = 0;

    /**
     * Encode one rectangle, without its header.
     * @param picture  The picture.
     * @param area     The rectangle.
     * @param out      The destination.
     */
    virtual void encode(const Framebuffer& picture, const Rect& area, ByteWriter& out) = 0;
};

/** The filter that a Tight encoder uses. */
enum class TightFilter { Automatic, Copy, Gradient };

/**
 * Make an encoder.
 * @param encoding  The encoding number.
 * @param filter    The filter for the Tight encoding.
 * @throws std::invalid_argument  There is no encoder for the number.
 */
std::unique_ptr<Encoder> makeEncoder(std::int32_t encoding,
                                     TightFilter filter = TightFilter::Automatic);

/** Get the numbers of the encodings that have an encoder. */
std::vector<std::int32_t> encoderNumbers();

}  // namespace solidvnc::test
