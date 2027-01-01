// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "layers.h"
#include "modules.h"
#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::ica {

/**
 * The data path of a Citrix session.
 *
 * It does the handshake. Then it is the stream of the commands of the
 * server: it joins the buffers and removes the encryption and the
 * compression.
 */
class Transport final : public InputStream {
public:
    /**
     * Use a network connection.
     * @param network  The connection.
     */
    explicit Transport(std::unique_ptr<Stream> network);

    /**
     * Do the handshake.
     * @param client  The values of this client.
     * @param key     The key for the Basic encryption, or nothing to select one.
     */
    void open(const ClientDescription& client, std::optional<std::uint8_t> key);

    /** Tell if the server uses the "Basic" encryption. */
    bool encrypted() const noexcept { return encrypted_; }

    /** Accept the connection. The server then starts its session. */
    void start();

    /**
     * Set a function that this stream calls before it waits for the network.
     * @param idle  The function.
     */
    void onIdle(std::function<void()> idle) { idle_ = std::move(idle); }

    std::size_t readSome(std::span<std::uint8_t> out) override;

    /**
     * Send commands to the server. Any thread can call this function.
     * @param commands  The commands. They must fit in one buffer.
     */
    void send(Bytes commands);

    /** Stop the connection. Any thread can call this function. */
    void shutdown() noexcept { network_->shutdown(); }

private:
    /** The first bytes of a connection, from each side. */
    void exchangeGreetings();

    /**
     * Send the records of the modules.
     * @param client      The values of this client.
     * @param generation  The generation of the server.
     */
    void sendModules(const ClientDescription& client, Generation generation);

    /** Read one buffer and use the layers. The result is in data_. */
    void receive();

    /**
     * Send a buffer through some of the layers. The caller must lock sendMutex_.
     * @param data   The buffer.
     * @param count  The number of layers, from the outer one.
     */
    void write(Bytes data, std::size_t count);

    std::unique_ptr<Stream> network_;
    ByteReader reader_;
    std::function<void()> idle_;
    std::vector<std::unique_ptr<Layer>> layers_;  ///< The outer layer is the first one.
    bool encrypted_ = false;
    Bytes data_;                ///< The commands of the last buffer.
    std::size_t position_ = 0;  ///< The number of bytes of data_ that readSome() gave.
    std::mutex sendMutex_;
};

}  // namespace solidvnc::ica
