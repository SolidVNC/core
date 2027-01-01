// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "encoders.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/rfb/client_session.h"

namespace solidvnc::test {

/** Makes the data that a VNC server sends. */
class ServerScript : public ByteWriter {
public:
    /**
     * Add the handshake of a server without a password.
     * @param size  The size of the screen.
     * @param name  The desktop name.
     */
    ServerScript& handshake(Size size, std::string_view name = "test");

    /**
     * Add the ServerInit message.
     * @param size  The size of the screen.
     * @param name  The desktop name.
     */
    ServerScript& init(Size size, std::string_view name = "test");

    /**
     * Start a FramebufferUpdate message.
     * @param rectangles  The number of rectangles.
     */
    ServerScript& update(std::uint16_t rectangles);

    /**
     * Add the header of a rectangle.
     * @param area      The rectangle.
     * @param encoding  The encoding number.
     */
    ServerScript& rectangle(const Rect& area, std::int32_t encoding);

    /**
     * Add a rectangle with its pixels.
     * @param encoder  The encoder.
     * @param picture  The picture.
     * @param area     The rectangle.
     */
    ServerScript& pixels(Encoder& encoder, const Framebuffer& picture, const Rect& area);
};

/** Keeps all of the events of a session. */
class EventLog : public SessionListener {
public:
    void onStateChanged(SessionState state) override { states.push_back(state); }
    bool onSecurity(const SecurityInfo& info) override;
    bool onIdentity(const ServerIdentity& identity) override;
    std::optional<Credentials> onCredentials(const CredentialRequest& request) override;
    void onNameChanged(const std::string& name) override { names.push_back(name); }
    void onLayoutChanged(Size size, const std::vector<Monitor>& list) override;
    void onUpdate(const Framebuffer& picture, const std::vector<Rect>& areas) override;
    void onCursor(const CursorImage& cursor) override { cursors.push_back(cursor); }
    void onClipboard(const std::string& text) override { clipboard.push_back(text); }
    void onBell() override { ++bells; }
    void onFeaturesChanged() override { ++featureChanges; }
    void onChat(const std::string& text, const std::string& sender) override {
        chat.push_back(sender + ": " + text);
    }

    std::optional<std::string> password;
    std::string userName;
    bool acceptSecurity = true;
    bool acceptIdentity = true;

    std::vector<SessionState> states;
    std::vector<SecurityInfo> security;
    std::vector<ServerIdentity> identities;
    std::vector<bool> requests;  ///< For each request, if it needs a user name.
    std::vector<std::string> names;
    std::vector<Size> sizes;
    std::vector<Monitor> monitors;
    std::vector<CursorImage> cursors;
    std::vector<std::string> clipboard;
    std::vector<Rect> damage;
    Framebuffer last;
    int updates = 0;
    int bells = 0;
    int featureChanges = 0;
    std::vector<std::string> chat;  ///< The sender, ": " and the text.
};

/** The result of playScript(). */
struct Played {
    SessionResult result;
    std::vector<std::uint8_t> written;
};

/**
 * Operate a client session with prepared server data.
 * @param server   The server data.
 * @param log      Receives the events.
 * @param options  The client settings.
 */
Played playScript(std::span<const std::uint8_t> server, SessionListener& log,
                  rfb::ClientOptions options = {});

}  // namespace solidvnc::test
