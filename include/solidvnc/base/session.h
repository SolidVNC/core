// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "solidvnc/base/feature.h"
#include "solidvnc/base/framebuffer.h"
#include "solidvnc/base/identity.h"
#include "solidvnc/base/peer_files.h"
#include "solidvnc/base/peer_listener.h"
#include "solidvnc/base/session_base.h"
#include "solidvnc/base/sign_in.h"

namespace solidvnc {

/** How a session protects its data. */
struct SecurityInfo {
    std::string name;            ///< The name of the method, for a person.
    int encryptionBits = 0;      ///< The key size, or 0 if the data is not encrypted.
    bool weakPassword = false;   ///< The method does not protect the password well.
    bool identified = false;     ///< The server has an identity that the user can examine.
};

/** The data that a server wants for the sign-in. */
struct CredentialRequest {
    SecurityInfo security;
    bool needsUserName = false;

    // Only a SolidVNC server gives these values.
    bool acceptsPassword = true;        ///< False if only the methods in tokens are possible.
    std::vector<TokenMethod> tokens{};  ///< The single sign-on methods, with the best one first.
    SignInBinding binding{};            ///< The value that a token must contain.
};

/** The answer to a CredentialRequest. */
struct Credentials {
    std::string userName;
    std::string password;

    /** The tokens for one of CredentialRequest::tokens, or null to use the password. */
    std::shared_ptr<TokenExchange> token{};
};

/** The shape of the remote mouse pointer. */
struct CursorImage {
    Size size;                  ///< The size. An empty size hides the pointer.
    Point hotspot;              ///< The point of the pointer that selects.
    std::vector<Pixel> pixels;  ///< 0xAARRGGBB values. AA is 0 or 255.

    bool operator==(const CursorImage&) const = default;
};

/** One screen of the remote computer. */
struct Monitor {
    std::uint32_t id = 0;
    Rect area;
    std::uint32_t flags = 0;

    bool operator==(const Monitor&) const = default;
};

/** The mouse buttons for sendPointer(). Join them with the | operator. */
enum PointerButton : std::uint8_t {
    kLeftButton = 1,
    kMiddleButton = 2,
    kRightButton = 4,
    kWheelUp = 8,
    kWheelDown = 16,
    kWheelLeft = 32,
    kWheelRight = 64,
};

/**
 * Receives the events of a session.
 *
 * All calls come from the thread that operates Session::run(). A function
 * can call the send functions and stop() of the session.
 */
class SessionListener : public PeerListener {
public:
    /**
     * The session went to a new step.
     * @param state  The new step.
     */
    virtual void onStateChanged(SessionState state) { static_cast<void>(state); }

    /**
     * The security method is known. This call comes before the sign-in.
     * @param info  The method.
     * @return False to stop, for example when the user does not accept a weak method.
     */
    virtual bool onSecurity(const SecurityInfo& info) {
        static_cast<void>(info);
        return true;
    }

    /**
     * The server showed its identity. This call comes after onSecurity() and
     * before the client sends a password. Compare the identity with the list
     * of known servers, or ask the user.
     * @param identity  The identity.
     * @return False to stop. This is the result if a listener does not have the function.
     */
    virtual bool onIdentity(const ServerIdentity& identity) {
        static_cast<void>(identity);
        return false;
    }

    /**
     * The server wants credentials.
     * @param request  The necessary data.
     * @return The credentials, or nothing to stop.
     */
    virtual std::optional<Credentials> onCredentials(const CredentialRequest& request) {
        static_cast<void>(request);
        return std::nullopt;
    }

    /**
     * The server has questions after onCredentials(), for example for a code.
     * This can occur more than one time.
     * @param request  The questions. Show that this text comes from the server.
     * @return One answer for each question, with up to kMaxAnswer bytes, or nothing to stop.
     */
    virtual std::optional<std::vector<std::string>> onQuestions(const SignInQuestions& request) {
        static_cast<void>(request);
        return std::nullopt;
    }

    /**
     * The name of the remote computer is known, or changed.
     * @param name  The name as UTF-8 text.
     */
    virtual void onNameChanged(const std::string& name) { static_cast<void>(name); }

    /**
     * The size or the screens of the remote computer changed.
     * @param size      The size of the full picture.
     * @param monitors  The screens. The list is empty if the server does not give them.
     */
    virtual void onLayoutChanged(Size size, const std::vector<Monitor>& monitors) {
        static_cast<void>(size);
        static_cast<void>(monitors);
    }

    /**
     * An update of the picture is complete.
     *
     * Do not keep the reference. Copy the damaged areas for use in a
     * different thread.
     *
     * @param picture  The full picture.
     * @param damage   The areas that changed.
     */
    virtual void onUpdate(const Framebuffer& picture, const std::vector<Rect>& damage) {
        static_cast<void>(picture);
        static_cast<void>(damage);
    }

    /**
     * The mouse pointer has a new shape.
     * @param cursor  The shape.
     */
    virtual void onCursor(const CursorImage& cursor) { static_cast<void>(cursor); }

    /**
     * The remote clipboard has new text.
     * @param text  The UTF-8 text.
     */
    virtual void onClipboard(const std::string& text) { static_cast<void>(text); }

    /** The remote computer made a sound signal. */
    virtual void onBell() {}
};

/**
 * The base class of the connections to a remote screen.
 *
 * VNC, RDP and X11 sessions have the same functions for a viewer. This
 * class has the parts that are the same for all of them: the listener, the
 * send functions and the view-only check.
 */
class Session : public SessionBase {
public:
    /**
     * Make a session.
     * @param listener  Receives the events. It must exist longer than the session.
     */
    explicit Session(SessionListener& listener) : listener_(listener) {}

    /** Get the optional functions that this connection has now. */
    virtual Feature features() const noexcept = 0;

    /**
     * Get the file transfers. The view-only mode does not stop them.
     * @return The transfers, or null if the protocol has none.
     */
    virtual PeerFiles* files() noexcept { return nullptr; }

    /**
     * Set the view-only mode. In this mode the session sends no input.
     * @param on  True to start the mode.
     */
    void setViewOnly(bool on) noexcept { viewOnly_ = on; }

    /** Tell if the view-only mode is on. */
    bool viewOnly() const noexcept { return viewOnly_; }

    /**
     * Send a key.
     * @param keysym  The X11 key symbol.
     * @param down    True when the user pushes the key, false when the user releases it.
     * @return False if the session cannot send input now.
     */
    bool sendKey(std::uint32_t keysym, bool down);

    /**
     * Send the position and the buttons of the mouse.
     * @param position  The position in the remote picture.
     * @param buttons   The PointerButton values of the buttons that are down.
     * @return False if the session cannot send input now.
     */
    bool sendPointer(Point position, std::uint8_t buttons);

    /**
     * Send text for the remote clipboard.
     * @param text  The UTF-8 text.
     * @return False if the session cannot send text now.
     */
    bool sendClipboard(std::string_view text);

    /**
     * Send a chat message. The view-only mode does not stop it.
     * @param text  The UTF-8 text, with up to kMaxChat bytes.
     * @return False if the session cannot send the text now.
     */
    bool sendChat(std::string_view text);

    /**
     * Tell the server that this computer starts or ends a recording of the session.
     * Call this function before a record::Recorder starts. The other side shows
     * it to the people there.
     *
     * The server can end the permission later. End the recording if
     * SessionListener::onFeaturesChanged() comes and features() has no
     * Feature::Recording.
     * @param on  True before the start, false after the end.
     */
    virtual RecordingNotice announceRecording(bool on) {
        static_cast<void>(on);
        return RecordingNotice::CannotTell;
    }

    /**
     * Set the printer for the print jobs of the server. The server gets it only
     * while the two sides permit Feature::Printing. Each call replaces the
     * printer of the call before, and the first one can come before run().
     * @param printer  The printer. Without a name, there is none.
     */
    virtual void setPrinter(Printer printer) { static_cast<void>(printer); }

    /**
     * Ask the server for a new size of the remote screen.
     * @param size  The new size.
     * @return False if the session cannot change the size now.
     */
    bool requestDesktopSize(Size size);

protected:
    void stateChanged(SessionState state) override { listener_.onStateChanged(state); }

    /**
     * Send a key. The base class checked the state.
     * @param keysym  The X11 key symbol.
     * @param down    True if the key goes down.
     */
    virtual void doSendKey(std::uint32_t keysym, bool down) = 0;

    /**
     * Send the mouse data. The base class checked the state.
     * @param position  The position in the remote picture.
     * @param buttons   The buttons that are down.
     */
    virtual void doSendPointer(Point position, std::uint8_t buttons) = 0;

    /**
     * Send clipboard text. The base class checked Feature::Clipboard.
     * @param text  The UTF-8 text.
     */
    virtual void doSendClipboard(std::string_view text) { static_cast<void>(text); }

    /**
     * Ask for a new size. The base class checked Feature::DesktopResize.
     * @param size  The new size.
     */
    virtual void doRequestDesktopSize(Size size) { static_cast<void>(size); }

    /**
     * Send a chat message. The base class checked Feature::Chat.
     * @param text  The UTF-8 text.
     * @return False if the text is not correct.
     */
    virtual bool doSendChat(std::string_view text) {
        static_cast<void>(text);
        return false;
    }

    /** Get the receiver of the events. */
    SessionListener& listener() noexcept { return listener_; }

private:
    /**
     * Do a send action if the session has a connection.
     * @param action  The action. It returns false after a failure.
     * @return False if the action did not occur or failed.
     */
    template <class Action>
    bool sendNow(Action action);

    /**
     * Do a send action if the session can send input.
     * @param action  The action.
     * @return False if the action did not occur or failed.
     */
    template <class Action>
    bool sendInput(Action action);

    SessionListener& listener_;
    std::atomic<bool> viewOnly_{false};
};

}  // namespace solidvnc
