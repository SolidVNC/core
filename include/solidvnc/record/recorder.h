// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "solidvnc/base/sound.h"
#include "solidvnc/base/stream.h"
#include "solidvnc/rfb/server_screen.h"

namespace solidvnc::rfb {
class DamageMap;
class SoundSender;
}  // namespace solidvnc::rfb

namespace solidvnc::record {

/** The settings of a recorder. */
struct RecorderOptions {
    /** The largest number of pictures in each second. */
    int picturesPerSecond = 10;

    /** The bits for the sound with two channels in each second, or 0 for no compression. */
    int soundBitRate = kDefaultSoundBitRate;
};

/**
 * Writes the picture, the sound and the chat of a session to a file. A Player
 * shows the file. docs/session-recordings.md gives the file format.
 *
 * The recorder gets the picture from a ServerScreen. A server gives the screen
 * that it shares. A viewer makes a screen, and calls ServerScreen::update() in
 * SessionListener::onUpdate().
 *
 * The recorder never gets keys, passwords or the clipboard. The program must
 * tell the connected people about the recording: refer to
 * Session::announceRecording() and ServerSession::announceRecording().
 *
 * A thread of the recorder writes the file. All functions are safe in all
 * threads, and only stop() waits for the disk.
 */
class Recorder final : private rfb::ServerScreen::Observer {
public:
    /**
     * Start a recording.
     * @param screen    The picture. It must exist longer than the recorder.
     * @param file      The file. An error of write() ends the recording.
     * @param onFailed  Tells that the recording ended, with a message for a
     *                  person. The thread of the recorder calls it. It must not
     *                  call stop() or delete the recorder.
     * @param options   The settings.
     */
    Recorder(rfb::ServerScreen& screen, std::unique_ptr<OutputStream> file,
             std::function<void(const std::string& message)> onFailed = {},
             RecorderOptions options = {});
    ~Recorder() override;

    /**
     * Add the sound of the remote computer.
     * @param format   The format.
     * @param samples  The samples.
     */
    void addSound(const SoundFormat& format, std::span<const std::int16_t> samples);

    /**
     * Add a chat message.
     * @param text    The UTF-8 text, with up to kMaxChat bytes.
     * @param sender  The UTF-8 name of the person who wrote it, with up to 255 bytes.
     */
    void addChat(std::string_view text, std::string_view sender);

    /**
     * Make or end a pause. The recording does not have the time of the pause.
     * @param on  True to start the pause.
     */
    void pause(bool on);

    /** Write the last data and the end of the file. */
    void stop();

    /** Get the length of the recording in milliseconds. */
    std::uint32_t duration() const;

    /** Get the number of bytes that are in the file. */
    std::uint64_t size() const;

private:
    class Writer;

    /** A chat message that waits for the thread. */
    struct Chat {
        std::uint32_t time = 0;
        std::string text;
        std::string sender;
    };

    void onScreenChanged(rfb::ServerScreen::Change change, std::span<const Rect> damage) override;

    /** Write the file until the end. This function has its own thread. */
    void write();

    /** Get the time in the recording. The caller has the lock. */
    std::uint32_t now() const;

    /** Tell if the picture, the name or the pointer changed. The caller has the lock. */
    bool hasPicture() const;

    /**
     * Write the changes of the picture, the name and the pointer.
     * @param lock  The lock. The function does not keep it while it writes.
     */
    void writePicture(std::unique_lock<std::mutex>& lock);

    /**
     * Write the sound and the chat messages that wait.
     * @param lock  The lock. The function does not keep it while it writes.
     */
    void writeEvents(std::unique_lock<std::mutex>& lock);

    rfb::ServerScreen& screen_;
    const std::function<void(const std::string&)> onFailed_;
    const std::uint32_t interval_;  ///< The shortest time between two pictures.

    std::condition_variable wake_;
    mutable std::mutex mutex_;  ///< Protects the values below.
    std::unique_ptr<rfb::DamageMap> damage_;
    bool layoutChanged_ = true;
    bool cursorChanged_ = true;
    bool nameChanged_ = true;
    std::unique_ptr<rfb::SoundSender> sound_;
    std::deque<Chat> chat_;
    bool paused_ = false;
    bool ending_ = false;
    std::uint64_t start_ = 0;       ///< The clock at the time 0 of the recording.
    std::uint64_t pauseStart_ = 0;  ///< The clock at the start of the pause, or at the end.
    std::uint64_t size_ = 0;

    std::unique_ptr<Writer> writer_;  ///< For the thread only.
    std::mutex stopMutex_;            ///< Protects thread_.
    std::thread thread_;
};

}  // namespace solidvnc::record
