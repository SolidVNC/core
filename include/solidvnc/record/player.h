// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "solidvnc/base/session.h"

namespace solidvnc {
class ByteReader;
}
namespace solidvnc::rfb {
class Decoder;
class SoundReader;
}  // namespace solidvnc::rfb

namespace solidvnc::record {

/** A file that a player reads. Only the thread of the player calls the functions. */
class Source {
public:
    virtual ~Source() = default;

    /** Get the number of bytes in the file. */
    virtual std::uint64_t size() = 0;

    /**
     * Read a part of the file.
     * @param position  The position of the first byte.
     * @param out       The destination. The file has all of these bytes.
     * @throws std::runtime_error  The program cannot read the file.
     */
    virtual void read(std::uint64_t position, std::span<std::uint8_t> out) = 0;
};

/** The settings of a player. */
struct PlayerOptions {
    /** The maximum number of pixels of the picture. */
    std::uint64_t maxPixels = 64ULL * 1024 * 1024;
};

/**
 * Plays the file of a Recorder.
 *
 * It is a session, thus a viewer can show it in the same window. The listener
 * gets the same events at the same times as in the recorded session. At the
 * end of the file, the session does not end. It waits for seek() or stop().
 * The functions that send input do nothing.
 *
 * All threads can call the functions.
 */
class Player final : public Session {
public:
    /**
     * Make a player.
     * @param file      The file.
     * @param listener  Receives the events. It must exist longer than the session.
     * @param options   The settings.
     */
    Player(std::unique_ptr<Source> file, SessionListener& listener, PlayerOptions options = {});
    ~Player() override;

    Feature features() const noexcept override { return Feature::None; }

    /**
     * Make or end a pause.
     * @param on  True to start the pause.
     */
    void pause(bool on);

    /**
     * Change the speed. There is sound only with the speed 1.
     * @param speed  1 is the usual speed. The limits are 0.1 and 100.
     */
    void setSpeed(double speed);

    /**
     * Go to a different time. There are no sound and chat events for the time
     * between the two.
     * @param time  The time in milliseconds.
     */
    void seek(std::uint32_t time);

    /** Get the current time in milliseconds. */
    std::uint32_t position() const;

    /** Get the length in milliseconds. It is 0 before the state Connected. */
    std::uint32_t duration() const;

    /** Get the start of the recording, in seconds since 1970 (UTC). */
    std::int64_t startTime() const;

    /** Tell if the recording has its end. It can have none after a power failure. */
    bool complete() const;

protected:
    void open() override;
    void step() override;
    void interrupt() noexcept override;
    void doSendKey(std::uint32_t, bool) override {}
    void doSendPointer(Point, std::uint8_t) override {}

private:
    /** A part of the file that does not need the parts before. */
    struct Segment {
        std::uint32_t time = 0;
        std::uint64_t position = 0;
    };

    /** The start of a block in the file. */
    struct Block {
        std::uint8_t type = 0;
        std::uint32_t time = 0;
        std::uint32_t size = 0;
        std::uint64_t data = 0;  ///< The position of the data.

        /** Get the position of the next block. */
        std::uint64_t end() const { return data + size; }
    };

    /**
     * Read the start of a block.
     * @param position  The position.
     * @return The block, or nothing if the file does not have all of it.
     */
    std::optional<Block> readBlock(std::uint64_t position);

    /**
     * Read the list of the segments at the end of the file.
     * @return False if the file has none.
     */
    bool readIndex();

    /** Find the segments in a file without a list. */
    void findSegments();

    /**
     * Use a block, and call the listener if quiet_ is false.
     * @param block  The block.
     */
    void use(const Block& block);

    // Each function uses one type of block.
    void useStart(ByteReader& reader);
    void usePicture(ByteReader& reader);
    void useCursor(ByteReader& reader);
    void useSound();
    void useChat();

    /**
     * Go to a time without events, and then show the picture.
     * @param time  The time.
     */
    void jump(std::uint32_t time);

    /** Tell the listener about the size, the name and the pointer. */
    void showAll();

    /** Get the current time. The caller has the lock. */
    std::uint32_t now() const;

    /**
     * Set the current time. The caller has the lock.
     * @param time  The time.
     */
    void setNow(std::uint32_t time);

    const std::unique_ptr<Source> file_;
    const PlayerOptions options_;
    std::vector<Segment> segments_;
    std::uint64_t end_ = 0;       ///< The position after the last complete block.
    std::uint64_t position_ = 0;  ///< The position of the next block.
    std::uint32_t used_ = 0;      ///< The time of the last block that was used.
    bool quiet_ = false;          ///< Call no listener.
    bool playSound_ = true;

    // The state of the session in the recording.
    std::vector<std::uint8_t> data_;
    std::unique_ptr<rfb::Decoder> decoder_;
    std::unique_ptr<rfb::SoundReader> sound_;
    Framebuffer picture_;
    std::vector<Monitor> monitors_;
    std::vector<Rect> damage_;
    CursorImage cursor_;
    std::string name_;

    std::condition_variable wake_;
    mutable std::mutex mutex_;  ///< Protects the values below.
    bool stopped_ = false;
    bool paused_ = false;
    double speed_ = 1;
    std::optional<std::uint32_t> target_;  ///< The time of seek().
    double clockTime_ = 0;                 ///< The time in the recording at clockStart_.
    std::uint64_t clockStart_ = 0;
    std::uint32_t duration_ = 0;
    std::int64_t startTime_ = 0;
    bool complete_ = false;
};

}  // namespace solidvnc::record
