// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "solidvnc/base/session.h"
#include "solidvnc/base/stream.h"
#include "solidvnc/rdp/options.h"

namespace solidvnc::rdp {

/**
 * A session with an RDP server, with our own code for the protocol.
 *
 * It will replace ClientSession, which uses FreeRDP. docs/rdp.md tells what it
 * supports now. It operates on all systems of SolidVNC, and FreeRDP does not.
 */
class NativeSession final : public Session {
public:
    /**
     * Make a session. It starts in run().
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

    std::unique_ptr<Parts> parts_;
};

}  // namespace solidvnc::rdp
