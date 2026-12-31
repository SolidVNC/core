// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>

#include "solidvnc/base/endpoint.h"
#include "solidvnc/base/stream.h"

namespace solidvnc {

namespace net {
enum class Event;
}

/** A TCP connection. */
class TcpStream final : public Stream {
public:
    /**
     * Start the network of the system. connect() also does this. On DOS it can
     * need many seconds, thus a program can do it before the user selects a
     * server.
     */
    static void prepare();

    /**
     * Connect to a server. If the name has more than one address, try each one.
     * @param endpoint  The address of the server.
     * @param timeout   The maximum time for each address.
     * @param stop      Optional. A different thread sets this value to true to
     *                  stop the attempt. The search for the name cannot stop.
     * @throws NetworkError    No address accepted the connection.
     * @throws CancelledError  The value of stop became true.
     */
    static std::unique_ptr<TcpStream> connect(
        const Endpoint& endpoint, std::chrono::milliseconds timeout = std::chrono::seconds(15),
        const std::atomic<bool>* stop = nullptr);

    ~TcpStream() override;
    TcpStream(const TcpStream&) = delete;
    TcpStream& operator=(const TcpStream&) = delete;

    std::size_t readSome(std::span<std::uint8_t> out) override;
    void write(std::span<const std::uint8_t> data) override;
    void shutdown() noexcept override;

    /** Get the numeric address and the port of the other computer. */
    const Endpoint& remote() const noexcept { return remote_; }

private:
    friend class TcpListener;

    /**
     * Take a socket that has a connection.
     * @param handle  The socket. The object closes it.
     * @param remote  The address of the other computer.
     */
    TcpStream(std::intptr_t handle, Endpoint remote);

    /**
     * Wait after a call that could not do its work. The wait has a time
     * limit, thus the caller must try again.
     * @param code   The error code of the call.
     * @param event  The event to wait for.
     * @throws NetworkError  The code is a real error.
     */
    void waitAfter(int code, net::Event event) const;

    std::intptr_t handle_;
    Endpoint remote_;
    std::atomic<bool> stopped_{false};
};

}  // namespace solidvnc
