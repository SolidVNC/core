// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "solidvnc/base/endpoint.h"
#include "solidvnc/base/session.h"
#include "solidvnc/rdp/options.h"

namespace solidvnc::rdp {

/**
 * A session with an RDP server, for example a Windows computer or xrdp.
 *
 * The library FreeRDP does the protocol. The user can type the domain in the
 * user name, as "DOMAIN\user" or "user@domain".
 */
class ClientSession final : public Session {
public:
    /**
     * Make a session. It connects in run().
     * @param server    The address of the server.
     * @param listener  Receives the events. It must exist longer than the session.
     * @param options   The settings.
     */
    ClientSession(const Endpoint& server, SessionListener& listener, ClientOptions options = {});
    ~ClientSession() override;

    Feature features() const noexcept override;

protected:
    void open() override;
    void step() override;
    void interrupt() noexcept override;
    void finish() noexcept override;
    void doSendKey(std::uint32_t keysym, bool down) override;
    void doSendPointer(Point position, std::uint8_t buttons) override;
    void doSendClipboard(std::string_view text) override;
    void doRequestDesktopSize(Size size) override;

private:
    class Engine;
    friend class Engine;

    std::unique_ptr<Engine> engine_;  ///< The parts that use the types of FreeRDP.
};

}  // namespace solidvnc::rdp
