// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <optional>

#include "little_endian.h"

namespace solidvnc::ica {

/**
 * A step that changes all of the data of a connection.
 *
 * Each layer adds a header to the data, and the two computers use the same
 * layers in the same sequence. One thread can receive while a different
 * thread sends.
 */
class Layer {
public:
    /** What a received buffer has. */
    struct Received {
        bool hasData = false;      ///< The buffer has data for the next layer.
        bool needsAnswer = false;  ///< The client must send the result of answer().
    };

    virtual ~Layer() = default;

    /** Get the number that identifies the layer in the handshake. */
    virtual std::uint8_t identifier() const = 0;

    /**
     * Use a buffer from the server.
     * @param data  The buffer. It becomes the data for the next layer.
     * @throws ProtocolError  The data is not correct.
     */
    virtual Received receive(Bytes& data) = 0;

    /** Make the answer to the last buffer, and use its effect on the data to the server. */
    virtual Bytes answer() = 0;

    /**
     * Change a buffer for the server.
     * @param data  The buffer.
     */
    virtual void send(Bytes& data) = 0;
};

/** The identifiers of the layers. */
constexpr std::uint8_t kBasicEncryption = 0x0B;
constexpr std::uint8_t kCompression = 0x0C;

/**
 * Make the layer for the "Basic" encryption. This method only mixes the data
 * with one byte, and that byte goes through the network. It protects nothing.
 * @param key  The byte, or nothing to select one.
 */
std::unique_ptr<Layer> makeBasicEncryption(std::optional<std::uint8_t> key);

/** Make the layer for the compression of the data from the server. */
std::unique_ptr<Layer> makeCompression();

}  // namespace solidvnc::ica
