// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "address.h"
#include "solidvnc/base/tcp_stream.h"
#include "solidvnc/p2p/direct_connection.h"

namespace solidvnc::p2p {

/** Divides the bytes of a TCP connection with a TURN server into packets (RFC 8656, section 12.5). */
class TurnFrames {
public:
    /**
     * Add bytes from the connection.
     * @param data  The bytes.
     */
    void add(ByteView data) { buffer_.insert(buffer_.end(), data.begin(), data.end()); }

    /**
     * Get the next packet.
     * @return The packet, or nothing if it is not complete.
     * @throws ProtocolError  The bytes are not a packet.
     */
    std::optional<Bytes> next();

private:
    Bytes buffer_;
    std::size_t start_ = 0;  ///< The bytes before this position are not necessary any more.
};

/**
 * Carries packets to a TURN server and back in a TCP connection. It loses
 * packets when the network is too slow, as UDP does, thus send() never waits.
 */
class TurnTunnel {
public:
    /**
     * Start to connect. A failure has the same effect as a server that does not answer.
     * @param server     The server.
     * @param encrypted  True to use TLS.
     * @param onPacket   Tells that receive() has a packet. It runs in a different thread.
     */
    TurnTunnel(Endpoint server, bool encrypted, std::function<void()> onPacket);
    ~TurnTunnel();
    TurnTunnel(const TurnTunnel&) = delete;
    TurnTunnel& operator=(const TurnTunnel&) = delete;

    /**
     * Send a packet.
     * @param packet  The packet.
     */
    void send(ByteView packet);

    /** Get a packet that arrived, or nothing. */
    std::optional<Bytes> receive();

private:
    /** Connect, and read packets until the end. */
    void read();

    /**
     * Write packets until the end.
     * @param out  The connection.
     */
    void write(Stream& out);

    /** End the connection. */
    void stop() noexcept;

    const Endpoint server_;
    const bool encrypted_;
    const std::function<void()> onPacket_;

    std::atomic<bool> stopped_{false};
    std::mutex mutex_;  ///< Protects the members below.
    std::condition_variable changed_;
    std::unique_ptr<TcpStream> tcp_;
    std::deque<Bytes> output_, input_;
    std::size_t outputSize_ = 0, inputSize_ = 0;
    std::thread thread_;  ///< The last member, because the thread uses the others.
};

}  // namespace solidvnc::p2p
