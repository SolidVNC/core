// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <condition_variable>
#include <functional>
#include <future>
#include <mutex>

#include "fake_codec.h"
#include "fake_server.h"
#include "pipe.h"
#include "screens.h"
#include "security.h"
#include "solidvnc/rfb/encodings.h"
#include "solidvnc/rfb/server_session.h"
#include "watched.h"

using namespace solidvnc;
using namespace solidvnc::test;
namespace enc = solidvnc::rfb::encoding;

namespace {

constexpr Size kSize{300, 200};

/** Get the certificate for all of the tests. */
const tls::Credentials& credentials() {
    static const tls::Credentials value = tls::Credentials::generate("test-server");
    return value;
}

/**
 * Keeps the events of one transfer in each direction.
 * @tparam Listener  The listener that gets the events.
 */
template <class Listener>
class FileLog : public Listener {
public:
    /** The events that the program uses in its own thread. */
    struct Transfer {
        FileId id = 0;  ///< The transfer that the other side offered.
        std::vector<std::uint8_t> received;
        bool ended = false;
        bool accepted = false;
        std::uint64_t confirmed = 0;
        bool saved = false;
        bool stopped = false;
    };

    void onFileOffered(FileId id, const FileInfo&) override {
        files.change([&] { transfer.id = id; });
    }
    void onFileAccepted(FileId, std::uint64_t) override {
        files.change([&] { transfer.accepted = true; });
    }
    void onFileData(FileId, std::span<const std::uint8_t> data) override {
        files.change([&] {
            transfer.received.insert(transfer.received.end(), data.begin(), data.end());
        });
    }
    void onFileConfirmed(FileId, std::uint64_t position) override {
        files.change([&] { transfer.confirmed = position; });
    }
    void onFileEnded(FileId) override {
        files.change([&] { transfer.ended = true; });
    }
    void onFileSaved(FileId) override {
        files.change([&] { transfer.saved = true; });
    }
    void onFileStopped(FileId, FileStop) override {
        files.change([&] { transfer.stopped = true; });
    }

    /**
     * Send a file, in the thread of the program.
     * @param to    The session.
     * @param data  The data of the file.
     * @return False if the transfer did not get to its end.
     */
    bool sendFile(PeerFiles& to, std::span<const std::uint8_t> data) {
        const FileId id = to.offer({"file", data.size(), 0});
        if (!files.waitFor([&] { return transfer.accepted || transfer.stopped; })) return false;
        while (!data.empty()) {
            const auto ready = [&] { return to.room(id) > 0 || transfer.stopped; };
            if (!files.waitFor(ready) || to.room(id) == 0) return false;
            const auto part = data.first(to.room(id));
            if (!to.send(id, part)) return false;
            data = data.subspan(part.size());
        }
        return to.end(id) && files.waitFor([&] { return transfer.saved || transfer.stopped; }) &&
               transfer.saved;
    }

    /**
     * Receive a file, in the thread of the program.
     * @param from  The session.
     * @return False if the transfer did not get to its end.
     */
    bool receiveFile(PeerFiles& from) {
        if (!files.waitFor([&] { return transfer.id != 0; }) || !from.accept(transfer.id)) {
            return false;
        }
        for (std::size_t position = 0;;) {
            bool ended = false;
            const bool changed = files.waitFor([&] {
                ended = transfer.ended;
                return transfer.received.size() > position || ended || transfer.stopped;
            });
            if (!changed || transfer.stopped) return false;
            files.change([&] { position = transfer.received.size(); });
            if (ended) return from.saved(transfer.id);
            from.confirm(transfer.id, position);
        }
    }

    Transfer transfer;
    Watched files;
};

/** Keeps the events of a server session. */
class ServerLog : public FileLog<rfb::ServerListener>, public Watched {
public:
    rfb::Decision onSignIn(const rfb::SignInAttempt& attempt) override {
        method = attempt.method();
        user = attempt.userName();
        security = attempt.security();
        if (attempt.method() == rfb::SignInMethod::NoPassword) return rfb::Decision::accept();
        return attempt.matches("secret") ? rfb::Decision::accept()
                                         : rfb::Decision::refuse("The password is not correct.");
    }
    rfb::Decision onApprove() override {
        std::this_thread::sleep_for(approvalTime);
        if (approve) approve();
        return approval;
    }
    void onConnected(bool value) override {
        change([&] { connected = true; shared = value; });
    }
    void onKey(std::uint32_t keysym, bool down) override {
        change([&] { keys.push_back({keysym, down}); });
    }
    void onPointer(Point position, std::uint8_t buttons) override {
        change([&] { pointer = position; pointerButtons = buttons; });
    }
    void onClipboard(const std::string& text) override {
        change([&] { clipboard = text; });
    }
    void onFeaturesChanged() override {
        change([&] { ++featureChanges; });
    }
    void onChat(const std::string& text, const std::string& sender) override {
        change([&] { chat.push_back(sender + ": " + text); });
    }
    bool onResizeRequest(const rfb::ScreenLayout& layout) override {
        if (!screen) return false;
        screen->resize(layout.size, layout.monitors);
        return true;
    }

    rfb::Decision approval = rfb::Decision::accept();
    std::chrono::milliseconds approvalTime{0};
    std::function<void()> approve;  ///< More work for onApprove().
    rfb::ServerScreen* screen = nullptr;  ///< Set this value to permit a new size.

    rfb::SignInMethod method{};
    std::string user;
    SecurityInfo security;
    bool connected = false;
    bool shared = false;
    std::vector<std::pair<std::uint32_t, bool>> keys;
    Point pointer;
    int pointerButtons = 0;
    std::string clipboard;
    int featureChanges = 0;
    std::vector<std::string> chat;  ///< The sender, ": " and the text.
};

/** An event log that a test can use while the session operates. */
class ClientLog : public FileLog<EventLog>, public Watched {
public:
    void onStateChanged(SessionState state) override {
        change([&] { EventLog::onStateChanged(state); });
    }
    void onNameChanged(const std::string& name) override {
        change([&] { EventLog::onNameChanged(name); });
    }
    void onLayoutChanged(Size size, const std::vector<Monitor>& list) override {
        change([&] { EventLog::onLayoutChanged(size, list); });
    }
    void onUpdate(const Framebuffer& picture, const std::vector<Rect>& areas) override {
        change([&] { EventLog::onUpdate(picture, areas); });
    }
    void onCursor(const CursorImage& cursor) override {
        change([&] { EventLog::onCursor(cursor); });
    }
    void onClipboard(const std::string& text) override {
        change([&] { EventLog::onClipboard(text); });
    }
    void onFeaturesChanged() override {
        change([&] { EventLog::onFeaturesChanged(); });
    }
    void onChat(const std::string& text, const std::string& sender) override {
        change([&] { EventLog::onChat(text, sender); });
    }
    void onBell() override {
        change([&] { EventLog::onBell(); });
    }
    void onSound(const SoundFormat&, std::span<const std::int16_t> samples) override {
        change([&] { sound.insert(sound.end(), samples.begin(), samples.end()); });
    }

    void onRecordingChanged(bool on) override {
        change([&] { recording = on; });
    }

    std::vector<std::int16_t> sound;
    bool recording = false;
};

/** A server and a client with a connection in memory. */
class Link {
public:
    /**
     * Start the two sides.
     * @param screen         The picture of the server.
     * @param server         The settings of the server.
     * @param client         The settings of the client.
     * @param password       The password of the user.
     * @param prepareServer  Changes the server log before the start.
     */
    explicit Link(rfb::ServerScreen& screen, rfb::ServerOptions server = {},
                  rfb::ClientOptions client = {}, const char* password = "secret",
                  const std::function<void(ServerLog&)>& prepareServer = {}) {
        clientLog.userName = "sam";
        clientLog.password = password;
        if (prepareServer) prepareServer(serverLog);
        auto [clientEnd, serverEnd] = makePipe();
        serverSession = std::make_unique<rfb::ServerSession>(std::move(serverEnd), screen,
                                                             credentials(), serverLog, server);
        clientSession = std::make_unique<rfb::ClientSession>(std::move(clientEnd), clientLog,
                                                             std::move(client));
        serverResult = std::async(std::launch::async, [this] { return serverSession->run(); });
        clientResult = std::async(std::launch::async, [this] { return clientSession->run(); });
    }
    ~Link() {
        clientSession->stop();
        serverSession->stop();
    }

    /**
     * Wait until the client has the same picture.
     * @param picture  The picture.
     */
    bool shows(const Framebuffer& picture) {
        return clientLog.waitFor([&] {
            return clientLog.last.size() == picture.size() && samePicture(clientLog.last, picture);
        });
    }

    ServerLog serverLog;
    ClientLog clientLog;
    std::unique_ptr<rfb::ServerSession> serverSession;
    std::unique_ptr<rfb::ClientSession> clientSession;
    std::future<SessionResult> serverResult;
    std::future<SessionResult> clientResult;
};

/**
 * Put a full picture on the screen.
 * @param screen   The screen.
 * @param picture  The picture.
 */
void show(rfb::ServerScreen& screen, const Framebuffer& picture) {
    const Rect all[] = {{0, 0, picture.size().width, picture.size().height}};
    screen.update(picture, all);
}

/** Get settings for a server that also accepts clients without encryption. */
rfb::ServerOptions openServer() {
    rfb::ServerOptions options;
    options.minimumKeyBits = 0;
    options.acceptVncPassword = true;
    options.acceptNoPassword = true;
    return options;
}

/**
 * Give prepared data to a server, and get the end of its session.
 * @param data     The data of the client.
 * @param options  The settings of the server.
 * @param log      Receives the events.
 */
SessionResult playClient(const ByteWriter& data, rfb::ServerOptions options, ServerLog& log) {
    rfb::ServerScreen screen(kSize, "test");
    auto [clientEnd, serverEnd] = makePipe();
    clientEnd->write(data.data());
    rfb::ServerSession session(std::move(serverEnd), screen, credentials(), log, options);
    auto result = std::async(std::launch::async, [&] { return session.run(); });
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    // The session ends itself, or it waits for more data and the test ends it.
    if (result.wait_until(end) != std::future_status::ready) session.stop();
    return result.get();
}

/**
 * Get the encoding that a server uses for its first rectangle.
 * @param numbers  The encoding numbers of the client.
 * @param memory   The compressionMemory of the server.
 */
std::int32_t firstEncoding(const std::vector<std::int32_t>& numbers, std::uint64_t memory) {
    rfb::ServerScreen screen(kSize, "test");
    ServerLog log;
    auto [clientEnd, serverEnd] = makePipe();
    ByteWriter data;
    data.text("RFB 003.008\n").u8(1).u8(1);
    data.u8(2).pad(1).u16(static_cast<std::uint16_t>(numbers.size()));
    for (const std::int32_t number : numbers) data.s32(number);
    data.u8(3).u8(0).u16(0).u16(0).u16(0xFFFF).u16(0xFFFF);
    clientEnd->write(data.data());
    rfb::ServerOptions options = openServer();
    options.compressionMemory = memory;
    rfb::ServerSession session(std::move(serverEnd), screen, credentials(), log, options);
    auto result = std::async(std::launch::async, [&] { return session.run(); });
    ByteReader reader(*clientEnd);
    reader.skip(12);           // The version.
    reader.skip(reader.u8());  // The security types.
    CHECK(reader.u32() == 0);
    reader.skip(20);           // The size and the pixel format.
    reader.skip(reader.u32());
    reader.skip(4 + 8);        // The start of the update, and the area.
    const auto number = static_cast<std::int32_t>(reader.u32());
    session.stop();
    return number;
}

}  // namespace

TEST_CASE("The server uses zstd only if the two sides have the memory for it") {
    const std::int32_t window = enc::kFirstZstdWindow;
    CHECK(firstEncoding({enc::kZstd, enc::kZrle, window + 20}, 1 << 20) == enc::kZstd);
    CHECK(firstEncoding({enc::kZrle, enc::kZstd, window + 20}, 1 << 20) == enc::kZrle);
    CHECK(firstEncoding({enc::kZstd, enc::kZrle, window + 20}, 1000) == enc::kZrle);
    CHECK(firstEncoding({enc::kZstd, enc::kZrle, window + 9}, 1 << 20) == enc::kZrle);
    CHECK(firstEncoding({enc::kZstd}, 1 << 20) == enc::kRaw);  // There is no window.
}

TEST_CASE("A client sees the picture of the server with each encoding") {
    rfb::ServerScreen screen(kSize, "Office PC");
    for (const std::int32_t number : {enc::kZstd, enc::kZrle, enc::kTight, enc::kHextile,
                                      enc::kRaw}) {
        CAPTURE(number);
        show(screen, textScreen(kSize, number));
        rfb::ClientOptions options;
        options.encodings = {number};
        options.minimumKeyBits = 256;
        Link link(screen, {}, options);
        CHECK(link.shows(textScreen(kSize, number)));
        CHECK(link.clientLog.names == std::vector<std::string>{"Office PC"});
        for (int round = 0; round < 5; ++round) {
            const Framebuffer picture = round % 2 ? photoScreen(kSize, round + 1)
                                                  : blockScreen(kSize, 9, round + 1);
            show(screen, picture);
            CHECK(link.shows(picture));
        }
        CHECK(link.serverLog.user == "sam");
        CHECK(link.serverLog.method == rfb::SignInMethod::UserName);
        CHECK(link.serverLog.security.encryptionBits == 256);
        CHECK(link.serverLog.shared);
    }
}

TEST_CASE("Many quick changes from one capture reach some clients") {
    rfb::ServerScreen screen(kSize, "test");
    Link first(screen), second(screen), third(screen, openServer());
    Framebuffer picture = textScreen(kSize);
    show(screen, picture);
    Random random(3);
    for (int i = 0; i < 400; ++i) {
        const Rect area{random.below(280), random.below(180), 1 + random.below(20),
                        1 + random.below(20)};
        picture.fill(area, random.next() & 0xFFFFFF);
        screen.update(picture, std::span(&area, 1));
    }
    CHECK(first.shows(picture));
    CHECK(second.shows(picture));
    CHECK(third.shows(picture));
}

TEST_CASE("The server sends only the pixels that changed") {
    rfb::ServerScreen screen(kSize, "test");
    Framebuffer picture = photoScreen(kSize);
    show(screen, picture);
    Link link(screen);
    REQUIRE(link.shows(picture));
    picture.fill({100, 50, 3, 2}, 0x123456);
    // The damage is much larger than the change, and the top byte has no function.
    Framebuffer capture = picture;
    for (int x = 0; x < kSize.width; ++x) capture.row(0)[x] |= 0xFF000000;
    show(screen, capture);
    REQUIRE(link.shows(picture));
    CHECK(link.clientLog.damage == std::vector<Rect>{{100, 50, 3, 2}});
}

TEST_CASE("The server uses the sign-in methods that its settings permit") {
    rfb::ServerScreen screen(kSize, "test");
    rfb::ServerOptions options;
    options.acceptUserName = false;
    SUBCASE("VNC password with encryption") {
        options.acceptVncPassword = true;
        Link link(screen, options);
        REQUIRE(link.serverLog.waitFor([&] { return link.serverLog.connected; }));
        CHECK(link.serverLog.method == rfb::SignInMethod::VncPassword);
        CHECK(link.serverLog.security.encryptionBits == 256);
        CHECK(!link.serverLog.security.weakPassword);
    }
    SUBCASE("No password with encryption") {
        options.acceptNoPassword = true;
        Link link(screen, options);
        REQUIRE(link.serverLog.waitFor([&] { return link.serverLog.connected; }));
        CHECK(link.serverLog.method == rfb::SignInMethod::NoPassword);
    }
    SUBCASE("No method") {
        ServerLog log;
        auto ends = makePipe();
        CHECK_THROWS_AS(rfb::ServerSession(std::move(ends.first), screen, credentials(), log,
                                           options),
                        std::invalid_argument);
    }
}

TEST_CASE("The client gets the reason of a refusal") {
    rfb::ServerScreen screen(kSize, "test");
    SUBCASE("The password is not correct") {
        rfb::ServerOptions options;
        SUBCASE("User name") {}
        SUBCASE("VNC password") {
            options.acceptUserName = false;
            options.acceptVncPassword = true;
        }
        Link link(screen, options, {}, "wrong");
        const SessionResult result = link.clientResult.get();
        CHECK(result.reason == EndReason::AuthenticationFailed);
        CHECK(result.message == "The password is not correct.");
        CHECK(link.serverResult.get().reason == EndReason::AuthenticationFailed);
        CHECK(!link.serverLog.connected);
    }
    SUBCASE("A person does not permit the connection") {
        Link link(screen, {}, {}, "secret", [](ServerLog& log) {
            log.approval = rfb::Decision::refuse("The user is busy.");
        });
        CHECK(link.clientResult.get().message == "The user is busy.");
    }
}

TEST_CASE("The handshake has a time limit, but a person can use more time") {
    rfb::ServerScreen screen(kSize, "test");
    rfb::ServerOptions options;
#ifdef SOLIDVNC_CLASSIC_MAC
    // The encryption alone can need some seconds in the simulator.
    options.handshakeTimeout = std::chrono::seconds(8);
#else
    options.handshakeTimeout = std::chrono::milliseconds(1500);
#endif
    SUBCASE("A client that sends nothing") {
        options.handshakeTimeout = std::chrono::milliseconds(50);
        ServerLog log;
        auto [clientEnd, serverEnd] = makePipe();
        rfb::ServerSession session(std::move(serverEnd), screen, credentials(), log, options);
        CHECK(session.run().reason == EndReason::TimedOut);
    }
    SUBCASE("A person who waits") {
        const auto approvalTime = options.handshakeTimeout + std::chrono::milliseconds(300);
        Link link(screen, options, {}, "secret", [&](ServerLog& log) { log.approvalTime = approvalTime; });
        CHECK(link.serverLog.waitFor([&] { return link.serverLog.connected; }));
    }
}

TEST_CASE("Input and other messages go in the two directions") {
    rfb::ServerScreen screen(kSize, "one");
    Link link(screen);
    REQUIRE(link.clientLog.waitFor([&] { return link.clientLog.updates > 0; }));
    REQUIRE(link.serverLog.waitFor([&] { return link.serverLog.connected; }));

    link.clientSession->sendKey(0xFF0D, true);
    link.clientSession->sendKey(0xFF0D, false);
    link.clientSession->sendPointer({5000, 7}, kLeftButton | kWheelUp);
    link.clientSession->sendClipboard("caf\xC3\xA9");
    CHECK(link.serverLog.waitFor([&] { return link.serverLog.clipboard == "caf\xC3\xA9"; }));
    CHECK(link.serverLog.keys ==
          std::vector<std::pair<std::uint32_t, bool>>{{0xFF0D, true}, {0xFF0D, false}});
    CHECK(link.serverLog.pointer == Point{299, 7});
    CHECK(link.serverLog.pointerButtons == (kLeftButton | kWheelUp));

    CHECK(link.serverSession->sendBell());
    CHECK(link.serverSession->sendClipboard("\xC3\xBC!"));
    screen.setName("two");
    screen.setCursor({{9, 1}, {4, 0}, std::vector<Pixel>(9, 0xFF112233)});
    CHECK(link.clientLog.waitFor([&] {
        return link.clientLog.bells == 1 && !link.clientLog.clipboard.empty() &&
               link.clientLog.names.back() == "two" && !link.clientLog.cursors.empty();
    }));
    CHECK(link.clientLog.clipboard.back() == "\xC3\xBC!");
    CHECK(link.clientLog.cursors.back().hotspot == Point{4, 0});
    CHECK(link.clientLog.cursors.back().pixels == std::vector<Pixel>(9, 0xFF112233));

    link.serverSession->stop();
    CHECK(link.serverResult.get().reason == EndReason::Stopped);
    CHECK(!link.serverSession->sendBell());
    CHECK(link.clientResult.get().reason == EndReason::ServerClosed);
}

TEST_CASE("The size of the screen changes from the two sides") {
    rfb::ServerScreen screen(kSize, "test");
    Link link(screen, {}, {}, "secret", [&](ServerLog& log) { log.screen = &screen; });
    REQUIRE(link.clientLog.waitFor([&] { return link.clientLog.updates > 0; }));

    screen.resize({500, 130}, {{7, {0, 0, 250, 130}, 0}, {8, {250, 0, 250, 130}, 0}});
    const Framebuffer wide = textScreen({500, 130});
    show(screen, wide);
    CHECK(link.shows(wide));
    CHECK(link.clientLog.monitors.size() == 2);

    CHECK(link.clientSession->requestDesktopSize({640, 480}));
    CHECK(link.clientLog.waitFor([&] { return link.clientLog.sizes.back() == Size{640, 480}; }));
    CHECK(screen.layout().size == Size{640, 480});
    CHECK(screen.layout().monitors.size() == 1);
    CHECK(screen.layout().monitors[0].id == 7);
    const Framebuffer photo = photoScreen({640, 480});
    show(screen, photo);
    CHECK(link.shows(photo));
}

TEST_CASE("A server can select the picture after the sign-in") {
    rfb::ServerScreen first(kSize, "first");
    rfb::ServerScreen second({70, 30}, "second");
    Framebuffer picture;
    picture.resize({70, 30});
    picture.fill({0, 0, 70, 30}, 0x00336699U);
    show(second, picture);
    std::promise<rfb::ServerSession*> session;
    Link link(first, {}, {}, "secret", [&](ServerLog& log) {
        log.approve = [&, future = session.get_future().share()] { future.get()->setScreen(second); };
    });
    session.set_value(link.serverSession.get());
    CHECK(link.shows(picture));
    CHECK(link.clientLog.names == std::vector<std::string>{"second"});
    CHECK_THROWS_AS(link.serverSession->setScreen(first), std::logic_error);
}

TEST_CASE("ServerScreen refuses values that are not correct") {
    CHECK_THROWS_AS(rfb::ServerScreen({0, 5}, ""), std::invalid_argument);
    CHECK_THROWS_AS(rfb::ServerScreen({70000, 5}, ""), std::invalid_argument);
    rfb::ServerScreen screen(kSize, "");
    CHECK_THROWS_AS(screen.setCursor({{4, 4}, {}, {}}), std::invalid_argument);
    CHECK_THROWS_AS(show(screen, textScreen({10, 10})), std::invalid_argument);
    // Areas out of the picture have no effect.
    const Framebuffer picture = textScreen(kSize);
    const Rect areas[] = {{-20, -20, 30, 30}, {290, 190, 500, 500}, {900, 900, 5, 5}};
    screen.update(picture, areas);
    std::vector<Pixel> copy(4, 1);
    screen.copy({299, 199, 2, 2}, copy);
    CHECK(copy == std::vector<Pixel>{picture.row(199)[299], 0, 0, 0});
}

TEST_CASE("Old clients and clients with errors get a safe answer") {
    ServerLog log;
    const auto reason = [&](const ByteWriter& data, rfb::ServerOptions options) {
        return playClient(data, options, log).reason;
    };
    const auto hello = [](const char* version) { return ByteWriter().text(version); };
    CHECK(reason(hello("GET / HTTP/1.1\r\n"), {}) == EndReason::ProtocolError);
    CHECK(reason(hello("RFB 003.003\n"), {}) == EndReason::Unsupported);
    CHECK(reason(hello("RFB 003.008\n").u8(2), openServer()) == EndReason::Stopped);
    CHECK(reason(hello("RFB 003.008\n").u8(2), {}) == EndReason::ProtocolError);
    CHECK(reason(hello("RFB 003.008\n").u8(1).u8(1).u8(99), openServer()) ==
          EndReason::ProtocolError);
    CHECK(reason(hello("RFB 003.008\n").u8(19).u8(0).u8(1), {}) == EndReason::Unsupported);
    CHECK(reason(hello("RFB 003.008\n").u8(19).u8(0).u8(2).u32(257), {}) ==
          EndReason::Unsupported);

    for (const char* version : {"RFB 003.003\n", "RFB 003.007\n", "RFB 003.008\n"}) {
        ServerLog events;
        ByteWriter data = hello(version);
        if (std::string_view(version) != "RFB 003.003\n") data.u8(1);
        rfb::ServerOptions options = openServer();
        options.acceptVncPassword = false;
        data.u8(0).u8(4).u8(1).pad(2).u32(65);
        CHECK(playClient(data, options, events).reason == EndReason::Stopped);
        CHECK(events.connected);
        CHECK(!events.shared);
        CHECK(events.keys.size() == 1);
    }
}

TEST_CASE("Two SolidVNC computers can chat if the server permits it") {
    rfb::ServerScreen screen(kSize, "test");
    rfb::ServerOptions server = openServer();
    rfb::ClientOptions client;
    server.features = client.features = Feature::Chat;

    SUBCASE("Chat in the two directions, and a change of the permission") {
        Link link(screen, server, client);
        const auto waitForChanges = [&](int count) {
            return link.clientLog.waitFor([&] { return link.clientLog.featureChanges == count; }) &&
                   link.serverLog.waitFor([&] { return link.serverLog.connected; });
        };
        REQUIRE(waitForChanges(1));
        REQUIRE(link.serverLog.waitFor([&] { return link.serverLog.featureChanges == 1; }));
        CHECK(has(link.clientSession->features(), Feature::Chat));
        link.clientSession->setViewOnly(true);
        CHECK(link.clientSession->sendChat("Hello \xC3\xBC\n\xFF"));
        CHECK(link.serverSession->sendChat("Hi"));
        CHECK(link.serverSession->sendChat(std::string(kMaxChat, 'x'), "Kim"));
        CHECK_FALSE(link.clientSession->sendChat(std::string(kMaxChat + 1, 'x')));
        CHECK_FALSE(link.clientSession->sendChat(""));
        CHECK(link.serverLog.waitFor([&] { return link.serverLog.chat.size() == 1; }));
        CHECK(link.serverLog.chat[0] == ": Hello \xC3\xBC\n\xEF\xBF\xBD");
        CHECK(link.clientLog.waitFor([&] { return link.clientLog.chat.size() == 2; }));
        CHECK(link.clientLog.chat[0] == ": Hi");
        CHECK(link.clientLog.chat[1] == "Kim: " + std::string(kMaxChat, 'x'));

        link.serverSession->permit(Feature::None);
        CHECK_FALSE(link.serverSession->sendChat("Hi"));
        REQUIRE(waitForChanges(2));
        CHECK_FALSE(link.clientSession->sendChat("Hi"));
        link.serverSession->permit(Feature::Chat);
        REQUIRE(waitForChanges(3));
        CHECK(link.clientSession->sendChat("again"));
        CHECK(link.serverLog.waitFor([&] { return link.serverLog.chat.size() == 2; }));
    }
    SUBCASE("One of the two sides does not have it") {
        SUBCASE("The server") { server.features = Feature::None; }
        SUBCASE("The client") { client.features = Feature::None; }
        Link link(screen, server, client);
        show(screen, photoScreen(kSize));
        REQUIRE(link.shows(photoScreen(kSize)));
        REQUIRE(link.serverLog.waitFor([&] { return link.serverLog.connected; }));
        CHECK(link.clientLog.featureChanges == 0);
        CHECK_FALSE(link.clientSession->sendChat("Hello"));
        CHECK_FALSE(link.serverSession->sendChat("Hello"));
    }
}

TEST_CASE("Files go in the two directions while the picture changes") {
    rfb::ServerScreen screen(kSize, "test");
    rfb::ServerOptions server = openServer();
    rfb::ClientOptions client;
    server.features = client.features = Feature::FilesToServer | Feature::FilesToClient;
    Link link(screen, server, client);
    REQUIRE(link.clientLog.waitFor([&] { return link.clientLog.featureChanges == 1; }));
    REQUIRE(link.serverLog.waitFor([&] { return link.serverLog.featureChanges == 1; }));
    PeerFiles& clientFiles = *link.clientSession->files();
    PeerFiles& serverFiles = link.serverSession->files();

    SUBCASE("Complete files") {
        std::vector<std::uint8_t> up(3'000'000), down(2'500'001);
        for (std::size_t i = 0; i < up.size(); ++i) up[i] = static_cast<std::uint8_t>(i * i >> 7);
        for (std::size_t i = 0; i < down.size(); ++i) down[i] = static_cast<std::uint8_t>(i >> 3);
        const auto start = [](auto action) { return std::async(std::launch::async, action); };
        std::future<bool> results[] = {
            start([&] { return link.clientLog.sendFile(clientFiles, up); }),
            start([&] { return link.serverLog.receiveFile(serverFiles); }),
            start([&] { return link.serverLog.sendFile(serverFiles, down); }),
            start([&] { return link.clientLog.receiveFile(clientFiles); })};
        for (int i = 0; i < 20; ++i) {
            const Framebuffer picture = i % 2 == 0 ? photoScreen(kSize) : textScreen(kSize);
            show(screen, picture);
            CHECK(link.shows(picture));
            CHECK(link.clientSession->sendKey('a', i % 2 == 0));
        }
        for (std::future<bool>& result : results) CHECK(result.get());
        CHECK(link.serverLog.transfer.received == up);
        CHECK(link.clientLog.transfer.received == down);
        CHECK(link.serverLog.waitFor([&] { return link.serverLog.keys.size() == 20; }));
    }
    SUBCASE("The end of the permission stops the transfer") {
        CHECK(clientFiles.offer({"file", 5, 0}) != 0);
        CHECK(link.serverLog.files.waitFor([&] { return link.serverLog.transfer.id != 0; }));
        link.serverSession->permit(Feature::FilesToClient);
        CHECK(link.clientLog.files.waitFor([&] { return link.clientLog.transfer.stopped; }));
        CHECK(clientFiles.offer({"file", 5, 0}) == 0);
        CHECK(serverFiles.offer({"file", 5, 0}) != 0);
    }
    SUBCASE("The end of the session stops the transfer") {
        const FileId id = clientFiles.offer({"file", 5, 0});
        link.serverSession->stop();
        link.clientResult.wait();
        CHECK_FALSE(clientFiles.stop(id, FileStop::Cancelled));
        CHECK(clientFiles.offer({"file", 5, 0}) == 0);
    }
}

TEST_CASE("The client plays the sound of the server") {
    rfb::ServerScreen screen(kSize, "test");
    rfb::ServerOptions server = openServer();
    rfb::ClientOptions client;
    server.features = client.features = Feature::Sound;
    Link link(screen, server, client);
    REQUIRE(link.serverLog.waitFor([&] { return link.serverLog.featureChanges == 1; }));
    const std::vector<std::int16_t> samples(44100 / 50 * 2, 5);
    CHECK(link.serverSession->sendSound({44100, 2}, samples));
    CHECK(link.clientLog.waitFor([&] { return link.clientLog.sound == samples; }));
    link.serverSession->permit(Feature::None);
    CHECK_FALSE(link.serverSession->sendSound({44100, 2}, samples));
}

TEST_CASE("A client without other functions also gets to know about a recording") {
    rfb::ServerScreen screen(kSize, "test");
    Link link(screen, openServer());
    REQUIRE(link.serverLog.waitFor([&] { return link.serverLog.connected; }));
    link.serverSession->announceRecording(true);
    CHECK(link.clientLog.waitFor([&] { return link.clientLog.recording; }));
    CHECK(link.clientSession->announceRecording(true) == RecordingNotice::NotPermitted);
    link.serverSession->announceRecording(false);
    CHECK(link.clientLog.waitFor([&] { return !link.clientLog.recording; }));
}

TEST_CASE("A client without encryption cannot use the SolidVNC channel") {
    ServerLog log;
    rfb::ServerOptions options = openServer();
    options.features = Feature::Chat;
    ByteWriter data;
    data.text("RFB 003.008\n").u8(1).u8(1);
    data.u8(2).pad(1).u16(1).s32(enc::kPeerChannel);
    data.u8(0x53).u8(0).u16(5).u8(1).u32(1);
    CHECK(playClient(data, options, log).reason == EndReason::ProtocolError);
    CHECK(log.featureChanges == 0);
}

namespace {

/** A screen with text and a window that plays video. */
class VideoScreen {
public:
    static constexpr Size kScreen{320, 240};
    static constexpr Rect kWindow{60, 50, 200, 140};

    VideoScreen() : screen(kScreen, "test"), picture(textScreen(kScreen)) { show(screen, picture); }

    /**
     * Play video until a condition is true.
     * @param condition  The condition.
     * @return False if this uses too much time.
     */
    bool playUntil(const std::function<bool()>& condition) {
        auto last = std::chrono::steady_clock::now();
        const auto end = last + std::chrono::seconds(20);
        while (!condition()) {
            if (std::chrono::steady_clock::now() > end) return false;
            const Framebuffer photo = photoScreen({kWindow.width, kWindow.height}, ++frame_);
            for (int y = 0; y < kWindow.height; ++y) {
                std::copy_n(photo.row(y), kWindow.width, picture.row(kWindow.y + y) + kWindow.x);
            }
            screen.update(picture, std::span(&kWindow, 1));
            const auto now = std::chrono::steady_clock::now();
            longestPause = std::max(longestPause, now - last);
            last = now;
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        return true;
    }

    rfb::ServerScreen screen;
    Framebuffer picture;
    std::chrono::steady_clock::duration longestPause{};  ///< The longest time between two frames.

private:
    std::uint32_t frame_ = 0;
};

}  // namespace

TEST_CASE("A video goes as H.264, and the exact picture follows") {
    VideoScreen video;
    const FakeCodec codec;
    rfb::ServerOptions server;
    rfb::ClientOptions client;
    server.video = client.video = &codec;
    Link link(video.screen, server, client);
    CHECK(link.shows(video.picture));
    for (int round = 1; round <= 2; ++round) {
        const int before = codec.decoded;
        CHECK(video.playUntil([&] { return codec.decoded >= before + 10; }));
        // Text that changes near the video is exact.
        video.picture.fill({0, 0, 320, 40}, 0x123456);
        video.screen.update(video.picture, std::vector<Rect>{{0, 0, 320, 40}});
        CHECK(link.shows(video.picture));
        // In a slow simulator, the video stops and starts again.
        const bool isSmooth = video.longestPause < std::chrono::milliseconds(200);
        CHECK((isSmooth ? codec.encoders == round : codec.encoders >= round));
    }
    // The size changes while the video plays.
    const int before = codec.decoded;
    CHECK(video.playUntil([&] { return codec.decoded >= before + 3; }));
    video.screen.resize({300, 200});
    show(video.screen, photoScreen({300, 200}));
    CHECK(link.shows(photoScreen({300, 200})));
}

TEST_CASE("A session continues if the video functions stop") {
    VideoScreen video;
    FakeCodec codec;
    rfb::ServerOptions server;
    rfb::ClientOptions client;
    server.video = client.video = &codec;
    SUBCASE("The server cannot encode") { codec.canEncode = false; }
    SUBCASE("The client cannot decode") { codec.framesToDecode = 3; }
    SUBCASE("The client has no functions") { client.video = nullptr; }
    SUBCASE("The server has no functions") { server.video = nullptr; }
    Link link(video.screen, server, client);
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    CHECK(video.playUntil([&] { return std::chrono::steady_clock::now() > end; }));
    CHECK(link.shows(video.picture));
    CHECK(codec.decoded <= 3);
}
