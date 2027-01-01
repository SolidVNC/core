// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <string>

namespace solidvnc {

/**
 * Receives the events of the functions between two SolidVNC computers. The
 * listeners of the client and of the server have this class as a base.
 */
class PeerListener {
public:
    virtual ~PeerListener() = default;

    /**
     * The other computer started, permitted or stopped one of the functions.
     * Call features() of the session to get the functions that are in use now.
     */
    virtual void onFeaturesChanged() {}

    /**
     * A chat message came from the other computer.
     * @param text    The UTF-8 text. It can have more than one line.
     * @param sender  The UTF-8 name of the person who wrote it. It is empty if
     *                this is the person of the connection. Only a server can
     *                give a name, for the messages of its other clients.
     */
    virtual void onChat(const std::string& text, const std::string& sender) {
        static_cast<void>(text);
        static_cast<void>(sender);
    }
};

}  // namespace solidvnc
