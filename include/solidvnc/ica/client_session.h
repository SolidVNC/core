// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <optional>
#include <string>

#include "solidvnc/base/session.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::ica {

/** The settings of a Citrix session. */
struct ClientOptions {
    /**
     * The size of the remote screen. A server can make a smaller one. The
     * maximum for WinFrame is 1920 x 1024.
     */
    Size screen{800, 600};

    /**
     * The number of colors of the remote screen: 16, 256, 1 << 15 or 1 << 24.
     * WinFrame has a maximum of 256. Later servers have a minimum of 1 << 15.
     */
    int colors = 1 << 24;

    /** The name that the administrator of the server sees, as UTF-8 text. */
    std::string clientName = "SolidVNC";

    /**
     * The key for the Basic encryption. The client usually selects one. Set
     * it only to read a recording again.
     */
    std::optional<std::uint8_t> basicKey;

    /** The maximum number of pixels of the remote picture. */
    std::uint64_t maxPixels = 4096 * 4096;
};

/**
 * A session with a Citrix server. It uses the ICA 3.0 protocol.
 *
 * MetaFrame XP and later servers ask for the credentials in onCredentials().
 * The user name can have a domain: "DOMAIN\name". If the user name is empty,
 * the user signs in on the remote screen. With WinFrame, this is always so.
 *
 * The session has no safe encryption. The listener gets this information in
 * onSecurity().
 */
class ClientSession final : public Session {
public:
    /**
     * Make a session.
     * @param stream    The connection to the server.
     * @param listener  Receives the events. It must exist longer than the session.
     * @param options   The settings.
     * @throws std::invalid_argument  An option is not correct.
     */
    ClientSession(std::unique_ptr<Stream> stream, SessionListener& listener,
                  ClientOptions options = {});
    ~ClientSession() override;

    Feature features() const noexcept override { return Feature::None; }

protected:
    void open() override;
    void step() override;
    void interrupt() noexcept override;
    void doSendKey(std::uint32_t keysym, bool down) override;
    void doSendPointer(Point position, std::uint8_t buttons) override;

private:
    class Core;

    std::unique_ptr<Core> core_;
};

}  // namespace solidvnc::ica
