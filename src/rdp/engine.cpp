// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "engine.h"

#include <freerdp/addin.h>
#include <freerdp/channels/cliprdr.h>
#include <freerdp/channels/disp.h>
#include <freerdp/channels/rdpgfx.h>
#include <freerdp/channels/rdpsnd.h>
#include <freerdp/client.h>
#include <freerdp/client/channels.h>
#include <freerdp/client/rdpgfx.h>
#include <freerdp/codec/color.h>
#include <freerdp/error.h>
#include <freerdp/gdi/gdi.h>
#include <freerdp/gdi/gfx.h>
#include <freerdp/settings.h>
#include <winpr/synch.h>
#include <winpr/winsock.h>
#include <winpr/wlog.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>
#include <utility>

#include "errors.h"
#include "pointer.h"
#include "solidvnc/base/approval.h"
#include "solidvnc/base/text.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::rdp {
namespace {

constexpr UINT32 kUsKeyboard = 0x0409;
constexpr UINT32 kTlsOnly = 1;           ///< The selected protocol: TLS without NLA.
constexpr DWORD kMaxWait = 1000;         ///< Milliseconds.
constexpr int kMaxPointerSide = 384;     ///< The largest pointer of the protocol.
constexpr Size kMinDesktop{200, 200};    ///< The limits of the display channel.
constexpr Size kMaxDesktop{8192, 8192};

// The cipher list of OpenSSL has no effect on TLS 1.3, where a server can
// always select AES-128. Thus the 256-bit setting uses TLS 1.2.
constexpr char kCiphers256[] = "ECDHE+AESGCM+AES256:ECDHE+CHACHA20:ECDHE+AES256:AES256";
constexpr UINT16 kTls12 = 0x0303;

/**
 * Stop if a function of FreeRDP failed.
 * @param result  The result of the function.
 */
void check(BOOL result) {
    if (!result) throw Error(EndReason::InternalError, "The RDP library has a failure.");
}

/** Divide "DOMAIN\user" in its two parts. The first part can be empty. */
std::pair<std::string, std::string> splitUserName(const std::string& name) {
    const std::size_t mark = name.find('\\');
    if (mark == name.npos) return {std::string(), name};
    return {name.substr(0, mark), name.substr(mark + 1)};
}

}  // namespace

// --- Life ---

void ClientSession::Engine::useFreeRdp() {
    static const bool ready = [] {
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
        // The library writes much text to the console. A developer can get it with WLOG_LEVEL.
        if (std::getenv("WLOG_LEVEL") == nullptr) WLog_SetLogLevel(WLog_GetRoot(), WLOG_OFF);
        return freerdp_register_addin_provider(findAddin, 0) == CHANNEL_RC_OK;
    }();
    if (!ready) throw Error(EndReason::InternalError, "Cannot start the RDP library.");
}

void ClientSession::Engine::Release::operator()(freerdp* instance) const noexcept {
    if (instance->context != nullptr) freerdp_context_free(instance);
    freerdp_free(instance);
}

ClientSession::Engine::Engine(ClientSession& session, const Endpoint& server,
                              ClientOptions options)
    : session_(session),
      options_(options),
      wake_(nullptr),
      clipboard_([this](const std::string& text) {
          guard([&] { session_.listener().onClipboard(text); });
      }, options.maxClipboard),
      sound_([this](const SoundFormat& format, std::span<const std::int16_t> samples) {
          guard([&] { session_.listener().onSound(format, samples); });
      }) {
    useFreeRdp();
    instance_.reset(freerdp_new());
    if (!instance_) throw std::bad_alloc();
    instance_->ContextSize = sizeof(Context);
    if (!freerdp_context_new(instance_.get())) throw std::bad_alloc();
    reinterpret_cast<Context*>(instance_->context)->engine = this;
    configure(server);
    setCallbacks();
    wake_ = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (wake_ == nullptr) throw std::bad_alloc();
}

ClientSession::Engine::~Engine() {
    instance_.reset();
    static_cast<void>(CloseHandle(wake_));
}

void ClientSession::Engine::configure(const Endpoint& server) {
    rdpSettings* const settings = instance_->context->settings;
    const auto setBool = [&](FreeRDP_Settings_Keys_Bool key, bool value) {
        check(freerdp_settings_set_bool(settings, key, value));
    };
    const auto setNumber = [&](FreeRDP_Settings_Keys_UInt32 key, UINT32 value) {
        check(freerdp_settings_set_uint32(settings, key, value));
    };
    const std::string host = server.host.empty() ? "localhost" : server.host;
    check(freerdp_settings_set_string(settings, FreeRDP_ServerHostname, host.c_str()));
    setNumber(FreeRDP_ServerPort, server.port != 0 ? server.port : kDefaultPort);

    check(freerdp_settings_set_string(settings, FreeRDP_ClientHostname,
                                      options_.clientName.c_str()));

    // The old RDP encryption is not safe, and the server has no certificate for it.
    setBool(FreeRDP_NlaSecurity, true);
    setBool(FreeRDP_TlsSecurity, true);
    setBool(FreeRDP_RdpSecurity, false);
    setBool(FreeRDP_ExtSecurity, false);
    setBool(FreeRDP_ExternalCertificateManagement, true);
    if (options_.minimumKeyBits > 128) {
        check(freerdp_settings_set_string(settings, FreeRDP_AllowedTlsCiphers, kCiphers256));
        check(freerdp_settings_set_uint16(settings, FreeRDP_TLSMinVersion, kTls12));
        check(freerdp_settings_set_uint16(settings, FreeRDP_TLSMaxVersion, kTls12));
    }

    // All calls to this class must come from the thread of the session.
    setNumber(FreeRDP_ThreadingFlags, THREADING_FLAGS_DISABLE_THREADS);
    setBool(FreeRDP_SynchronousStaticChannels, true);
    setBool(FreeRDP_SynchronousDynamicChannels, true);

    setNumber(FreeRDP_DesktopWidth, static_cast<UINT32>(options_.desktopSize.width));
    setNumber(FreeRDP_DesktopHeight, static_cast<UINT32>(options_.desktopSize.height));
    setNumber(FreeRDP_ColorDepth, static_cast<UINT32>(options_.colorBits));
    setBool(FreeRDP_RemoteFxCodec, true);
    setBool(FreeRDP_NSCodec, true);
    setBool(FreeRDP_SupportGraphicsPipeline, true);
    setBool(FreeRDP_GfxProgressive, true);
    setBool(FreeRDP_GfxH264, false);  // It needs a patent license.
    setNumber(FreeRDP_KeyboardLayout, kUsKeyboard);
    setBool(FreeRDP_UnicodeInput, true);
    setBool(FreeRDP_HasHorizontalWheel, true);

    setBool(FreeRDP_RedirectClipboard, true);
    setBool(FreeRDP_SupportDisplayControl, true);
    // loadChannels() starts these two again.
    setBool(FreeRDP_NetworkAutoDetect, false);
    setBool(FreeRDP_SupportHeartbeatPdu, false);
    setBool(FreeRDP_SupportMultitransport, false);
    setBool(FreeRDP_DeviceRedirection, false);
    // Only newer versions of FreeRDP have this setting, thus the result is not important.
    static_cast<void>(freerdp_settings_set_value_for_name(
        settings, "FreeRDP_SupportMultitransportUdp", "FALSE"));
}

void ClientSession::Engine::setCallbacks() {
    instance_->PreConnect = onPreConnect;
    instance_->PostConnect = onPostConnect;
    instance_->VerifyX509Certificate = onCertificate;
    instance_->AuthenticateEx = onAuthenticate;
    instance_->LoadChannels = loadChannels;
    wPubSub* const events = instance_->context->pubSub;
    check(PubSub_SubscribeChannelConnected(events, onChannelConnected) >= 0);
    check(PubSub_SubscribeChannelDisconnected(events, onChannelDisconnected) >= 0);
}

void ClientSession::Engine::connect() {
    started_ = true;
    const BOOL result = freerdp_connect(instance_.get());
    rethrow();
    if (!result) throwError(freerdp_get_last_error(instance_->context), false);
    connected_ = true;
    keys_.acceptCharacters(
        freerdp_settings_get_bool(instance_->context->settings, FreeRDP_UnicodeInput));
    // A viewer changes the keys of the number pad itself, thus the server needs Num Lock.
    check(freerdp_input_send_synchronize_event(instance_->context->input, KBD_SYNC_NUM_LOCK));
}

void ClientSession::Engine::wait() {
    rdpContext* const context = instance_->context;
    HANDLE handles[MAXIMUM_WAIT_OBJECTS] = {wake_};
    const DWORD count = freerdp_get_event_handles(context, handles + 1, MAXIMUM_WAIT_OBJECTS - 1);
    if (count == 0) throwError(freerdp_get_last_error(context), true);
    if (WaitForMultipleObjects(count + 1, handles, FALSE, kMaxWait) == WAIT_FAILED) {
        throw NetworkError("The network connection failed.");
    }

    std::deque<std::function<void()>> work;
    {
        const std::scoped_lock lock(workMutex_);
        static_cast<void>(ResetEvent(wake_));
        work.swap(work_);
    }
    for (const std::function<void()>& action : work) action();

    const BOOL result = freerdp_check_event_handles(context);
    rethrow();
    if (result && !freerdp_shall_disconnect_context(context)) return;
    if (failedResize() && freerdp_reconnect(instance_.get())) return rethrow();
    rethrow();
    throwError(freerdp_get_last_error(context), true);
}

bool ClientSession::Engine::failedResize() {
    if (!std::exchange(resizing_, false) || session_.stopping()) return false;
    const rdpContext* const context = instance_->context;
    return freerdp_get_last_error(context) == FREERDP_ERROR_SUCCESS &&
           freerdp_get_state(context) < CONNECTION_STATE_ACTIVE;
}

void ClientSession::Engine::abort() noexcept {
    static_cast<void>(freerdp_abort_connect_context(instance_->context));
    static_cast<void>(SetEvent(wake_));
}

void ClientSession::Engine::disconnect() noexcept {
    if (!started_) return;
    static_cast<void>(freerdp_disconnect(instance_.get()));
    if (instance_->context->gdi != nullptr) gdi_free(instance_.get());
}

void ClientSession::Engine::post(std::function<void()> work) {
    const std::scoped_lock lock(workMutex_);
    work_.push_back(std::move(work));
    static_cast<void>(SetEvent(wake_));
}

template <class Action>
BOOL ClientSession::Engine::guard(Action action) noexcept {
    if (error_) return FALSE;
    try {
        action();
        return TRUE;
    } catch (...) {
        error_ = std::current_exception();
        return FALSE;
    }
}

void ClientSession::Engine::rethrow() {
    if (error_) std::rethrow_exception(std::exchange(error_, nullptr));
}

Feature ClientSession::Engine::features() const noexcept {
    return (clipboard_.ready() ? Feature::Clipboard : Feature::None) |
           (canResize_ ? Feature::DesktopResize : Feature::None);
}

// --- Handshake ---

BOOL ClientSession::Engine::onPreConnect(freerdp* instance) {
    // FreeRDP forgets a stop that came before this step.
    return !of(instance->context).session_.stopping();
}

BOOL ClientSession::Engine::loadChannels(freerdp* instance) {
    rdpSettings* const settings = instance->context->settings;
    if (of(instance->context).options_.sound) {
        // New servers use the dynamic channel, and the others use the static one.
        const std::string device = std::string("sys:") + Sound::kDevice;
        const char* const arguments[] = {RDPSND_CHANNEL_NAME, device.c_str()};
        if (!freerdp_client_add_static_channel(settings, std::size(arguments), arguments) ||
            !freerdp_client_add_dynamic_channel(settings, std::size(arguments), arguments)) {
            return FALSE;
        }
    }
    // FreeRDP adds the channels for local disks and for sound if these
    // settings are on at this time. The server would then send its sound.
    return freerdp_client_load_channels(instance) &&
           freerdp_settings_set_bool(settings, FreeRDP_NetworkAutoDetect, TRUE) &&
           freerdp_settings_set_bool(settings, FreeRDP_SupportHeartbeatPdu, TRUE);
}

PVIRTUALCHANNELENTRY ClientSession::Engine::findAddin(LPCSTR name, LPCSTR device, LPCSTR type,
                                                      DWORD flags) {
    if (name != nullptr && device != nullptr && std::strcmp(name, RDPSND_CHANNEL_NAME) == 0 &&
        std::strcmp(device, Sound::kDevice) == 0) {
        // FreeRDP changes the pointer back to the correct type.
        return reinterpret_cast<PVIRTUALCHANNELENTRY>(
            reinterpret_cast<void (*)()>(onSoundChannel));
    }
    return freerdp_channels_load_static_addin_entry(name, device, type, flags);
}

UINT VCAPITYPE ClientSession::Engine::onSoundChannel(PFREERDP_RDPSND_DEVICE_ENTRY_POINTS channel) {
    return of(freerdp_rdpsnd_get_context(channel->rdpsnd)).sound_.attach(*channel);
}

int ClientSession::Engine::onCertificate(freerdp* instance, const BYTE* data, size_t length,
                                         const char*, UINT16, DWORD) {
    Engine& self = of(instance->context);
    const bool accepted = self.guard([&] {
        self.approveServer({reinterpret_cast<const char*>(data), length});
    });
    return accepted ? 1 : -1;
}

void ClientSession::Engine::approveServer(const std::string& certificate) {
    session_.setState(SessionState::Authenticating);
    const bool strong = options_.minimumKeyBits > 128;
    security_ = {strong ? "TLS 1.2, 256-bit" : "TLS, 128-bit or more", strong ? 256 : 128, false,
                 true};
    approveSecurity(session_.listener(), security_, options_.minimumKeyBits);
    approveIdentity(session_.listener(), tls::identityFromPem(certificate));
    // With NLA, FreeRDP asks for the credentials after this step. Without NLA
    // it asked before the server showed its certificate, and got no answer.
    if (freerdp_settings_get_uint32(instance_->context->settings, FreeRDP_SelectedProtocol) ==
        kTlsOnly) {
        signIn();
    }
}

BOOL ClientSession::Engine::onAuthenticate(freerdp* instance, char**, char**, char**,
                                           rdp_auth_reason reason) {
    if (reason != AUTH_NLA) return TRUE;
    Engine& self = of(instance->context);
    return self.guard([&] { self.signIn(); });
}

void ClientSession::Engine::signIn() {
    Credentials answer = askCredentials(session_.listener(), {security_, true});
    const auto [domain, user] = splitUserName(answer.userName);
    rdpSettings* const settings = instance_->context->settings;
    const bool correct =
        freerdp_settings_set_string(settings, FreeRDP_Username, user.c_str()) &&
        freerdp_settings_set_string(settings, FreeRDP_Domain, domain.c_str()) &&
        freerdp_settings_set_string(settings, FreeRDP_Password, answer.password.c_str());
    wipe(answer.password);
    check(correct);
}

// --- Picture ---

BOOL ClientSession::Engine::onPostConnect(freerdp* instance) {
    Engine& self = of(instance->context);
    return self.guard([&] { self.startPicture(); });
}

Size ClientSession::Engine::checkedSize() const {
    const rdpSettings* const settings = instance_->context->settings;
    const Size size{
        static_cast<int>(freerdp_settings_get_uint32(settings, FreeRDP_DesktopWidth)),
        static_cast<int>(freerdp_settings_get_uint32(settings, FreeRDP_DesktopHeight))};
    if (size.width <= 0 || size.height <= 0 || size.area() > options_.maxPixels) {
        throw LimitError("The screen of the server is too large.");
    }
    return size;
}

void ClientSession::Engine::startPicture() {
    const Size size = checkedSize();
    rdpContext* const context = instance_->context;
    check(gdi_init(instance_.get(), PIXEL_FORMAT_BGRX32));
    context->update->BeginPaint = onBeginPaint;
    context->update->EndPaint = onEndPaint;
    context->update->DesktopResize = onDesktopResize;
    context->update->PlaySound = onPlaySound;

    rdpPointer pointer{};
    pointer.size = sizeof pointer;
    pointer.New = [](rdpContext*, rdpPointer*) -> BOOL { return TRUE; };
    pointer.Free = [](rdpContext*, rdpPointer*) {};
    pointer.Set = onPointerSet;
    pointer.SetNull = onPointerHide;
    pointer.SetDefault = onPointerDefault;
    pointer.SetPosition = [](rdpContext*, UINT32, UINT32) -> BOOL { return TRUE; };
    graphics_register_pointer(context->graphics, &pointer);

    session_.listener().onNameChanged(
        freerdp_settings_get_string(context->settings, FreeRDP_ServerHostname));
    picture_.resize(size);
    session_.listener().onLayoutChanged(size, {});
}

BOOL ClientSession::Engine::onBeginPaint(rdpContext* context) {
    HGDI_WND window = context->gdi->primary->hdc->hwnd;
    window->invalid->null = TRUE;
    window->ninvalid = 0;
    return TRUE;
}

BOOL ClientSession::Engine::onEndPaint(rdpContext* context) {
    Engine& self = of(context);
    return self.guard([&] { self.showChanges(); });
}

void ClientSession::Engine::showChanges() {
    const rdpGdi* const gdi = instance_->context->gdi;
    const HGDI_WND window = gdi->primary->hdc->hwnd;
    if (window->invalid->null || window->ninvalid <= 0) return;

    std::vector<Rect> damage;
    const Rect screen{0, 0, std::min(picture_.size().width, gdi->width),
                      std::min(picture_.size().height, gdi->height)};
    for (INT32 i = 0; i < window->ninvalid; ++i) {
        const GDI_RGN& region = window->cinvalid[i];
        const Rect area = Rect{region.x, region.y, region.w, region.h}.intersect(screen);
        if (area.empty()) continue;
        for (int y = area.y; y < area.y + area.height; ++y) {
            const BYTE* const source =
                gdi->primary_buffer + static_cast<std::size_t>(y) * gdi->stride;
            const Pixel* const from = reinterpret_cast<const Pixel*>(source) + area.x;
            // The codecs write different values in the byte that has no color.
            std::transform(from, from + area.width, picture_.row(y) + area.x,
                           [](Pixel pixel) { return pixel & 0x00FFFFFF; });
        }
        damage.push_back(area);
    }
    window->invalid->null = TRUE;
    window->ninvalid = 0;
    if (!damage.empty()) session_.listener().onUpdate(picture_, damage);
}

BOOL ClientSession::Engine::onDesktopResize(rdpContext* context) {
    Engine& self = of(context);
    return self.guard([&] { self.resizePicture(); });
}

void ClientSession::Engine::resizePicture() {
    const Size size = checkedSize();
    check(gdi_resize(instance_->context->gdi, static_cast<UINT32>(size.width),
                     static_cast<UINT32>(size.height)));
    if (size == picture_.size()) return;
    picture_.resize(size);
    session_.listener().onLayoutChanged(size, {});
}

BOOL ClientSession::Engine::onPlaySound(rdpContext* context, const PLAY_SOUND_UPDATE*) {
    Engine& self = of(context);
    return self.guard([&] { self.session_.listener().onBell(); });
}

// --- Mouse pointer ---

BOOL ClientSession::Engine::onPointerSet(rdpContext* context, rdpPointer* pointer) {
    Engine& self = of(context);
    return self.guard([&] { self.showPointer(*pointer); });
}

BOOL ClientSession::Engine::onPointerHide(rdpContext* context) {
    Engine& self = of(context);
    return self.guard([&] { self.session_.listener().onCursor({}); });
}

BOOL ClientSession::Engine::onPointerDefault(rdpContext* context) {
    Engine& self = of(context);
    return self.guard([&] { self.session_.listener().onCursor(arrowPointer()); });
}

void ClientSession::Engine::showPointer(const rdpPointer& pointer) {
    if (pointer.width > kMaxPointerSide || pointer.height > kMaxPointerSide) {
        throw LimitError("The mouse pointer of the server is too large.");
    }
    CursorImage cursor{{static_cast<int>(pointer.width), static_cast<int>(pointer.height)},
                       {static_cast<int>(pointer.xPos), static_cast<int>(pointer.yPos)},
                       {}};
    if (cursor.size.area() == 0) return session_.listener().onCursor({});
    cursor.pixels.resize(static_cast<std::size_t>(cursor.size.area()));
    if (!freerdp_image_copy_from_pointer_data(
            reinterpret_cast<BYTE*>(cursor.pixels.data()), PIXEL_FORMAT_BGRA32, 0, 0, 0,
            pointer.width, pointer.height, pointer.xorMaskData, pointer.lengthXorMask,
            pointer.andMaskData, pointer.lengthAndMask, pointer.xorBpp,
            &instance_->context->gdi->palette)) {
        throw ProtocolError("The mouse pointer of the server is not correct.");
    }
    for (Pixel& pixel : cursor.pixels) pixel = pixel >> 31 ? pixel | 0xFF000000 : 0;
    session_.listener().onCursor(cursor);
}

// --- Channels ---

void ClientSession::Engine::onChannelConnected(void* context,
                                               const ChannelConnectedEventArgs* event) {
    Engine& self = of(static_cast<rdpContext*>(context));
    self.guard([&] { self.useChannel(event->name, event->pInterface, true); });
}

void ClientSession::Engine::onChannelDisconnected(void* context,
                                                  const ChannelDisconnectedEventArgs* event) {
    Engine& self = of(static_cast<rdpContext*>(context));
    self.guard([&] { self.useChannel(event->name, event->pInterface, false); });
}

void ClientSession::Engine::useChannel(const std::string& name, void* object, bool connected) {
    rdpGdi* const gdi = instance_->context->gdi;
    if (name == RDPGFX_DVC_CHANNEL_NAME) {
        auto* const graphics = static_cast<RdpgfxClientContext*>(object);
        if (connected) {
            check(gdi_graphics_pipeline_init(gdi, graphics));
        } else {
            gdi_graphics_pipeline_uninit(gdi, graphics);
        }
    } else if (name == CLIPRDR_SVC_CHANNEL_NAME) {
        clipboard_.attach(connected ? static_cast<CliprdrClientContext*>(object) : nullptr);
    } else if (name == DISP_DVC_CHANNEL_NAME) {
        canResize_ = connected;
        display_ = connected ? static_cast<DispClientContext*>(object) : nullptr;
    }
}

// --- Data for the server ---

void ClientSession::Engine::sendKey(std::uint32_t keysym, bool down) {
    rdpInput* const input = instance_->context->input;
    for (const KeyEvent& event : keys_.translate(keysym, down)) {
        switch (event.key.kind) {
            case Key::Kind::Position:
                freerdp_input_send_keyboard_event_ex(input, event.down, event.repeat,
                                                     event.key.code);
                break;
            case Key::Kind::Character:
                freerdp_input_send_unicode_keyboard_event(
                    input, event.down ? 0 : KBD_FLAGS_RELEASE, event.key.code);
                break;
            case Key::Kind::Pause:
                // The sequence of this key also has its end.
                if (event.down) freerdp_input_send_keyboard_pause_event(input);
                break;
        }
    }
}

void ClientSession::Engine::sendPointer(Point position, std::uint8_t buttons) {
    for (const MouseEvent& event : mouse_.translate(position, buttons)) {
        freerdp_input_send_mouse_event(instance_->context->input, event.flags, event.x, event.y);
    }
}

void ClientSession::Engine::requestDesktopSize(Size size) {
    if (display_ == nullptr) return;
    DISPLAY_CONTROL_MONITOR_LAYOUT layout{};
    layout.Flags = DISPLAY_CONTROL_MONITOR_PRIMARY;
    // The protocol wants an even width.
    layout.Width = static_cast<UINT32>(
        std::clamp(size.width, kMinDesktop.width, kMaxDesktop.width) & ~1);
    layout.Height = static_cast<UINT32>(
        std::clamp(size.height, kMinDesktop.height, kMaxDesktop.height));
    layout.DesktopScaleFactor = 100;
    layout.DeviceScaleFactor = 100;
    resizing_ = display_->SendMonitorLayout(display_, 1, &layout) == CHANNEL_RC_OK;
}

}  // namespace solidvnc::rdp
