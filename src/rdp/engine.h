// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <freerdp/client/disp.h>
#include <freerdp/event.h>
#include <freerdp/freerdp.h>

#include <atomic>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "clipboard.h"
#include "input.h"
#include "sound.h"
#include "solidvnc/rdp/client_session.h"

namespace solidvnc::rdp {

/**
 * Connects a session to FreeRDP.
 *
 * FreeRDP calls the functions of this class in the thread of the session.
 * It is C code, thus an exception must not go through it. The class keeps
 * the first exception and throws it when FreeRDP returned.
 *
 * Other threads put their work in a list with post(), because most functions
 * of FreeRDP are safe only in one thread.
 */
class ClientSession::Engine {
public:
    /** The arguments are those of the session. */
    Engine(ClientSession& session, const Endpoint& server, ClientOptions options);
    ~Engine();

    /** Connect and sign in. */
    void connect();

    /** Wait for data from the server or for work from post(), and use it. */
    void wait();

    /** Make connect() and wait() stop soon. Any thread can call this function. */
    void abort() noexcept;

    /** Close the connection. */
    void disconnect() noexcept;

    /**
     * Do some work in the thread of the session.
     * @param work  The work.
     */
    void post(std::function<void()> work);

    /** Get the optional functions that the server has now. */
    Feature features() const noexcept;

    /**
     * Send a key.
     * @param keysym  The X11 key symbol.
     * @param down    True if the key goes down.
     */
    void sendKey(std::uint32_t keysym, bool down);

    /**
     * Send the mouse data.
     * @param position  The position in the remote picture.
     * @param buttons   The buttons that are down.
     */
    void sendPointer(Point position, std::uint8_t buttons);

    /**
     * Send clipboard text.
     * @param text  The UTF-8 text.
     */
    void sendClipboard(const std::string& text) { clipboard_.send(text); }

    /**
     * Ask for a new size of the screen.
     * @param size  The new size.
     */
    void requestDesktopSize(Size size);

private:
    /** The context of FreeRDP with a link to this object. FreeRDP makes the memory. */
    struct Context {
        rdpContext base;
        Engine* engine;
    };

    /** Releases a FreeRDP instance. */
    struct Release {
        void operator()(freerdp* instance) const noexcept;
    };

    /**
     * Get the object of a context.
     * @param context  The context.
     */
    static Engine& of(rdpContext* context) { return *reinterpret_cast<Context*>(context)->engine; }

    /**
     * Do an action for FreeRDP and keep its exception.
     * @param action  The action.
     * @return FALSE if the action failed.
     */
    template <class Action>
    BOOL guard(Action action) noexcept;

    /** Throw the exception that guard() kept. */
    void rethrow();

    /** Write the settings of FreeRDP. */
    void configure(const Endpoint& server);

    /** Give FreeRDP the functions below. */
    void setCallbacks();

    /** Stop if the server wants a screen that is larger than the limit. */
    Size checkedSize() const;

    /**
     * Tell if the connection stopped because of a new screen size.
     *
     * xrdp 0.9 can send a part of the picture at an incorrect time while the
     * size changes. FreeRDP then stops. The session on the server continues,
     * thus a new connection solves this. The function permits it one time
     * for each request.
     */
    bool failedResize();

    /**
     * Ask the user about the security and the certificate.
     * @param certificate  The certificate as PEM text.
     */
    void approveServer(const std::string& certificate);

    /** Ask the user for the credentials, and give them to FreeRDP. */
    void signIn();

    /** Prepare the picture. */
    void startPicture();

    /** Tell the listener about the changed areas. */
    void showChanges();

    /** Use the new size of the remote screen. */
    void resizePicture();

    /**
     * Start or stop to use a channel.
     * @param name       The name of the channel.
     * @param object     The object of the channel.
     * @param connected  True at the start.
     */
    void useChannel(const std::string& name, void* object, bool connected);

    /**
     * Show the shape of a mouse pointer.
     * @param pointer  The shape.
     */
    void showPointer(const rdpPointer& pointer);

    /** Prepare FreeRDP one time for this program. */
    static void useFreeRdp();

    // The functions for FreeRDP. The parameters are those of FreeRDP.
    static BOOL onPreConnect(freerdp* instance);
    static BOOL loadChannels(freerdp* instance);
    static PVIRTUALCHANNELENTRY findAddin(LPCSTR name, LPCSTR device, LPCSTR type, DWORD flags);
    static UINT VCAPITYPE onSoundChannel(PFREERDP_RDPSND_DEVICE_ENTRY_POINTS channel);
    static BOOL onPostConnect(freerdp* instance);
    static int onCertificate(freerdp* instance, const BYTE* data, size_t length, const char* host,
                             UINT16 port, DWORD flags);
    static BOOL onAuthenticate(freerdp* instance, char** user, char** password, char** domain,
                               rdp_auth_reason reason);
    static BOOL onBeginPaint(rdpContext* context);
    static BOOL onEndPaint(rdpContext* context);
    static BOOL onDesktopResize(rdpContext* context);
    static BOOL onPlaySound(rdpContext* context, const PLAY_SOUND_UPDATE* sound);
    static void onChannelConnected(void* context, const ChannelConnectedEventArgs* event);
    static void onChannelDisconnected(void* context, const ChannelDisconnectedEventArgs* event);
    static BOOL onPointerSet(rdpContext* context, rdpPointer* pointer);
    static BOOL onPointerHide(rdpContext* context);
    static BOOL onPointerDefault(rdpContext* context);

    ClientSession& session_;
    ClientOptions options_;
    SecurityInfo security_;
    std::unique_ptr<freerdp, Release> instance_;
    std::exception_ptr error_;
    bool started_ = false;    ///< connect() began, thus disconnect() has work.
    bool connected_ = false;  ///< The handshake is complete.

    HANDLE wake_;  ///< Stops the wait when there is new work.
    std::mutex workMutex_;
    std::deque<std::function<void()>> work_;

    Framebuffer picture_;
    KeyTranslator keys_;
    MouseTranslator mouse_;
    Clipboard clipboard_;
    Sound sound_;
    DispClientContext* display_ = nullptr;
    std::atomic<bool> canResize_{false};
    bool resizing_ = false;  ///< The client asked for a new size.
};

}  // namespace solidvnc::rdp
