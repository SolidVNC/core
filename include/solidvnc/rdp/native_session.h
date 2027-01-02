// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "solidvnc/base/endpoint.h"
#include "solidvnc/base/session.h"
#include "solidvnc/base/stream.h"
#include "solidvnc/rdp/options.h"

namespace solidvnc::rdp {

struct Redirection;

/**
 * A session with an RDP server, with our own code for the protocol.
 *
 * It will replace ClientSession, which uses FreeRDP. docs/rdp.md tells what it
 * supports now. It operates on all systems of SolidVNC, and FreeRDP does not.
 */
class NativeSession final : public Session {
public:
    /**
     * Connects to a computer: TcpStream::connect(). It throws a NetworkError if this is not possible.
     */
    using Connector = std::function<std::unique_ptr<Stream>(const Endpoint&)>;

    /**
     * Make a session. It connects in run(), and again if the server sends the
     * user to a different computer.
     * @param server     The address of the server.
     * @param connector  Connects to the computers.
     * @param listener   Receives the events. It must exist longer than the session.
     * @param options    The settings.
     */
    NativeSession(Endpoint server, Connector connector, SessionListener& listener,
                  const ClientOptions& options = {});

    /**
     * Make a session with one connection. It starts in run(), and cannot use a
     * different computer.
     * @param stream    The connection to the server.
     * @param name      The name of the server, for onNameChanged().
     * @param listener  Receives the events. It must exist longer than the session.
     * @param options   The settings.
     */
    NativeSession(std::unique_ptr<Stream> stream, std::string name, SessionListener& listener,
                  const ClientOptions& options = {});
    ~NativeSession() override;

    Feature features() const noexcept override;

protected:
    void open() override;
    void step() override;
    void interrupt() noexcept override;
    void doSendKey(std::uint32_t keysym, bool down) override;
    void doSendPointer(Point position, std::uint8_t buttons) override;
    void doSendClipboard(std::string_view text) override;
    void doRequestDesktopSize(Size size) override;

private:
    struct Parts;

    /** Get the connection that operates now. It is null before the first one. */
    std::shared_ptr<Parts> parts() const;

    /**
     * Use a connection. Wait until the server accepts input.
     * @param stream       The connection.
     * @param host         The name of the server.
     * @param redirection  The message of the server that sent the client to this one, or null.
     */
    void start(std::unique_ptr<Stream> stream, const std::string& host,
               const Redirection* redirection);

    /**
     * Connect to the computers that the servers give, until one of them stays.
     * @param target  The first one.
     */
    void follow(Redirection target);

    Endpoint server_;
    Connector connector_;             ///< Empty if there is only one connection.
    std::unique_ptr<Stream> stream_;  ///< The first connection, until open() uses it.
    ClientOptions options_;
    std::optional<Credentials> credentials_;  ///< Those of the user, until the session started.
    int redirections_ = 0;                    ///< The number of servers that sent the client away.
    mutable std::mutex mutex_;                ///< Protects the next member.
    std::shared_ptr<Parts> parts_;
};

}  // namespace solidvnc::rdp
