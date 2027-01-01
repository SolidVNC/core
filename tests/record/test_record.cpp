// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <chrono>
#include <cstring>
#include <future>
#include <memory>
#include <thread>

#include "memory_file.h"
#include "screens.h"
#include "solidvnc/base/error.h"
#include "solidvnc/record/player.h"
#include "solidvnc/record/recorder.h"
#include "solidvnc/record/recording_file.h"
#include "temporary_directory.h"
#include "watched.h"

using namespace solidvnc;
using namespace solidvnc::test;
using namespace std::chrono_literals;

namespace {

constexpr Size kSize{300, 200};

/** Keeps the events of a player. */
class Viewer : public SessionListener, public Watched {
public:
    void onStateChanged(SessionState value) override {
        change([&] { state = value; });
    }
    void onLayoutChanged(Size size, const std::vector<Monitor>& list) override {
        change([&] { sizes.push_back(size); monitors = list; });
    }
    void onNameChanged(const std::string& value) override {
        change([&] { names.push_back(value); });
    }
    void onCursor(const CursorImage& value) override {
        change([&] { cursor = value; });
    }
    void onUpdate(const Framebuffer& value, const std::vector<Rect>&) override {
        change([&] { picture = value; ++updates; });
    }
    void onSound(const SoundFormat&, std::span<const std::int16_t> samples) override {
        change([&] { sound += samples.size(); });
    }
    void onChat(const std::string& text, const std::string& sender) override {
        change([&] { chat.push_back(sender + ": " + text); });
    }

    SessionState state = SessionState::Idle;
    std::vector<Size> sizes;
    std::vector<Monitor> monitors;
    std::vector<std::string> names;
    CursorImage cursor;
    Framebuffer picture;
    int updates = 0;
    std::size_t sound = 0;
    std::vector<std::string> chat;
};

/** A player that operates. */
class Playback {
public:
    /**
     * Start to play.
     * @param file  The file.
     */
    explicit Playback(std::unique_ptr<record::Source> file)
        : player(std::move(file), viewer),
          result(std::async(std::launch::async, [this] { return player.run(); })) {}
    explicit Playback(Bytes file) : Playback(std::make_unique<MemorySource>(std::move(file))) {}
    ~Playback() { player.stop(); }

    /**
     * Wait until the viewer has a picture.
     * @param picture  The picture.
     */
    bool shows(const Framebuffer& picture) {
        return viewer.waitFor([&] {
            return viewer.picture.size() == picture.size() && samePicture(viewer.picture, picture);
        });
    }

    Viewer viewer;
    record::Player player;
    std::future<SessionResult> result;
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

/** Get a pointer with two visible pixels. */
CursorImage makeCursor() { return {{2, 1}, {1, 0}, {0xFF102030, 0xFF405060}}; }

/** Record two sizes with sound and chat, and get the file. */
Bytes recordSession() {
    Bytes file;
    rfb::ServerScreen screen(kSize, "first name");
    show(screen, textScreen(kSize));
    record::Recorder recorder(screen, std::make_unique<MemoryFile>(file), {},
                              {.picturesPerSecond = 100});
    screen.setCursor(makeCursor());
    recorder.addChat("Hello", "Kim");
    recorder.addSound({48000, 2}, std::vector<std::int16_t>(9600, 100));
    std::this_thread::sleep_for(150ms);
    recorder.addChat("The size changes", "");
    screen.resize({100, 80}, {{7, {0, 0, 100, 80}, 0}});
    show(screen, photoScreen({100, 80}));
    screen.setName("second name");
    std::this_thread::sleep_for(50ms);
    recorder.stop();
    CHECK(recorder.size() == file.size());
    CHECK(recorder.duration() >= 200);
    return file;
}

}  // namespace

TEST_CASE("A player shows what the recorder got") {
    const Bytes file = recordSession();
    Playback playback(file);
    Viewer& viewer = playback.viewer;
    REQUIRE(playback.shows(photoScreen({100, 80})));
    REQUIRE(viewer.waitFor([&] {
        return viewer.names.size() == 2 && viewer.chat.size() == 2 && viewer.sound == 9600 &&
               viewer.cursor == makeCursor();
    }));
    CHECK(playback.player.complete());
    CHECK(playback.player.startTime() > 1'600'000'000);
    CHECK(viewer.sizes == std::vector<Size>{kSize, {100, 80}});
    CHECK(viewer.monitors == std::vector<Monitor>{{7, {0, 0, 100, 80}, 0}});
    CHECK(viewer.names == std::vector<std::string>{"first name", "second name"});
    CHECK(viewer.chat == std::vector<std::string>{"Kim: Hello", ": The size changes"});
    CHECK_FALSE(playback.player.sendChat("no"));

    SUBCASE("It goes back and waits at the end") {
        while (playback.player.position() < playback.player.duration()) {
            std::this_thread::sleep_for(1ms);
        }
        CHECK(viewer.state == SessionState::Connected);
        playback.player.pause(true);
        playback.player.seek(100);
        CHECK(playback.shows(textScreen(kSize)));
        CHECK(playback.player.position() == 100);
        CHECK(viewer.chat.size() == 2);  // A jump gives no chat and no sound.
        CHECK(viewer.sound == 9600);
        playback.player.seek(0xFFFFFFFF);
        CHECK(playback.shows(photoScreen({100, 80})));
        CHECK(playback.player.position() == playback.player.duration());
        playback.player.seek(120);
        CHECK(playback.shows(textScreen(kSize)));
        playback.player.setSpeed(50);
        playback.player.pause(false);
        CHECK(playback.shows(photoScreen({100, 80})));
    }
    playback.player.stop();
    CHECK(playback.result.get().reason == EndReason::Stopped);
}

TEST_CASE("A recording goes to the disk and comes back") {
    const TemporaryDirectory directory("record_test");
    const std::string path = directory.file("caf\xC3\xA9" + std::string(record::kFileExtension));
    rfb::ServerScreen screen(kSize, "disk");
    show(screen, textScreen(kSize));
    {
        record::Recorder recorder(screen, record::createRecording(path));
        // A player can show the first part before the recorder stops.
        for (int i = 0; i < 1000 && recorder.size() < 1000; ++i) std::this_thread::sleep_for(5ms);
        CHECK(Playback(record::openRecording(path)).shows(textScreen(kSize)));
        recorder.stop();
        CHECK(diskEntry(path, false).size == recorder.size());
    }
    Playback playback(record::openRecording(path));
    CHECK(playback.shows(textScreen(kSize)));
    CHECK(playback.player.complete());

    CHECK_THROWS_WITH(record::createRecording(path), "There is a file with this name.");
    CHECK_THROWS_AS(record::createRecording(directory.file("none/file.svr")), std::runtime_error);
    CHECK_THROWS_AS(record::openRecording(directory.file("none.svr")), std::runtime_error);
    std::uint8_t byte = 0;
    const auto source = record::openRecording(path);
    CHECK_THROWS_AS(source->read(source->size(), {&byte, 1}), std::runtime_error);
}

TEST_CASE("A recording without its end is not lost") {
    Bytes file = recordSession();
    file.resize(file.size() - 30);
    Playback playback(file);
    REQUIRE(playback.shows(photoScreen({100, 80})));
    CHECK_FALSE(playback.player.complete());
    CHECK(playback.player.duration() > 100);
    playback.player.pause(true);
    playback.player.seek(100);
    CHECK(playback.shows(textScreen(kSize)));
}

TEST_CASE("A pause is not in the recording") {
    Bytes file;
    rfb::ServerScreen screen(kSize, "");
    record::Recorder recorder(screen, std::make_unique<MemoryFile>(file), {},
                              {.picturesPerSecond = 1000});
    show(screen, textScreen(kSize));
    std::this_thread::sleep_for(100ms);
    recorder.pause(true);
    const std::uint32_t duration = recorder.duration();
    const std::uint64_t size = recorder.size();
    show(screen, photoScreen(kSize));
    recorder.addChat("secret", "Kim");
    recorder.addSound({48000, 2}, std::vector<std::int16_t>(9600, 100));
    std::this_thread::sleep_for(200ms);
    CHECK(recorder.duration() == duration);
    CHECK(recorder.size() == size);
    show(screen, blockScreen(kSize, 5, 1));
    recorder.pause(false);
    std::this_thread::sleep_for(20ms);
    recorder.stop();
    CHECK(recorder.duration() < duration + 200);

    Playback playback(file);
    REQUIRE(playback.shows(blockScreen(kSize, 5, 1)));
    CHECK(playback.viewer.chat.empty());
    CHECK(playback.viewer.sound == 0);
}

TEST_CASE("The recorder limits the number of pictures") {
    Bytes file;
    rfb::ServerScreen screen(kSize, "");
    record::Recorder recorder(screen, std::make_unique<MemoryFile>(file));
    for (int i = 0; i < 100; ++i) {
        show(screen, blockScreen(kSize, 5, static_cast<std::uint32_t>(i)));
        std::this_thread::sleep_for(3ms);
    }
    recorder.stop();
    recorder.stop();
    Playback playback(file);
    REQUIRE(playback.shows(blockScreen(kSize, 5, 99)));
    const int possible = static_cast<int>(recorder.duration() / 100) + 2;
    CHECK(playback.viewer.updates <= possible);
}

TEST_CASE("The recording ends if the disk is full") {
    Bytes file;
    rfb::ServerScreen screen(kSize, "");
    show(screen, textScreen(kSize));
    std::promise<std::string> message;
    record::Recorder recorder(screen, std::make_unique<MemoryFile>(file, 50'000),
                              [&](const std::string& text) { message.set_value(text); });
    while (recorder.size() == 0) std::this_thread::sleep_for(1ms);
    show(screen, photoScreen(kSize));
    CHECK(message.get_future().get() == "The disk is full.");
    recorder.addChat("ignored", "");
    recorder.stop();
    Playback playback(file);
    CHECK(playback.shows(textScreen(kSize)));
}

TEST_CASE("The player refuses a file that is not correct") {
    const auto reason = [](Bytes file, record::PlayerOptions options = {}) {
        Viewer viewer;
        record::Player player(std::make_unique<MemorySource>(std::move(file)), viewer, options);
        return player.run().reason;
    };
    const Bytes good = recordSession();
    CHECK(reason({}) == EndReason::ProtocolError);
    CHECK(reason(Bytes(100, 'S')) == EndReason::ProtocolError);
    CHECK(reason(Bytes(good.begin(), good.begin() + 28)) == EndReason::ProtocolError);
    Bytes changed = good;
    changed[19] = 2;
    CHECK(reason(changed) == EndReason::Unsupported);
    CHECK(reason(good, {.maxPixels = 1000}) == EndReason::LimitExceeded);
    changed = good;
    changed[28 + 9 + 1] = 1;  // The picture is too small for its rectangles.
    CHECK(reason(changed) == EndReason::ProtocolError);
}
