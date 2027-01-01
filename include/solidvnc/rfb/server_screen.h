// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "solidvnc/base/framebuffer.h"
#include "solidvnc/base/session.h"

namespace solidvnc::rfb {

class VideoFinder;

/** The size of the shared picture, and the screens in it. */
struct ScreenLayout {
    Size size;
    std::vector<Monitor> monitors;
};

/**
 * The picture that a server shows. All of its sessions share one object.
 *
 * All functions are safe in all threads. They never wait for a client. The
 * calls of update() and resize() must come one after the other, for example
 * from one capture thread.
 */
class ServerScreen {
public:
    static constexpr int kMaxSide = 0xFFFF;

    /** Gives the time. All threads can call it. */
    using Clock = std::function<std::chrono::steady_clock::time_point()>;

    /**
     * Make a black picture.
     * @param size      The size.
     * @param name      The name of the computer as UTF-8 text.
     * @param monitors  The screens. An empty list is one screen with the full size.
     * @param clock     Gives the time for the search for video. Only a test needs a different one.
     * @throws std::invalid_argument  The size is not from 1 to kMaxSide.
     */
    ServerScreen(Size size, std::string name, std::vector<Monitor> monitors = {},
                 Clock clock = &std::chrono::steady_clock::now);
    ~ServerScreen();
    ServerScreen(const ServerScreen&) = delete;
    ServerScreen& operator=(const ServerScreen&) = delete;

    /**
     * Copy the changed parts of the picture.
     *
     * The function compares the pixels, and the sessions send only the parts
     * that are really different. The top byte of a pixel has no function.
     *
     * @param pixels  The first pixel of the full picture. It must have the size of layout().
     * @param stride  The number of pixels from one row to the next.
     * @param damage  The areas that possibly changed.
     */
    void update(const Pixel* pixels, std::ptrdiff_t stride, std::span<const Rect> damage);

    /**
     * Copy the changed parts of the picture.
     * @param picture  The full picture.
     * @param damage   The areas that possibly changed.
     * @throws std::invalid_argument  The picture does not have the size of layout().
     */
    void update(const Framebuffer& picture, std::span<const Rect> damage);

    /**
     * Change the size or the screens. The new pixels are black until the
     * next update(). A client that cannot change its size keeps the old one.
     * @param size      The size.
     * @param monitors  The screens. An empty list is one screen with the full size.
     * @throws std::invalid_argument  The size is not from 1 to kMaxSide.
     */
    void resize(Size size, std::vector<Monitor> monitors = {});

    /**
     * Change the shape of the mouse pointer. The clients draw it.
     * @param cursor  The shape.
     * @throws std::invalid_argument  The shape is larger than 1024 pixels, or has missing pixels.
     */
    void setCursor(CursorImage cursor);

    /**
     * Change the name of the computer.
     * @param name  The name as UTF-8 text.
     */
    void setName(std::string name);

    /** Get the size and the screens. */
    ScreenLayout layout() const;

    /**
     * Get the part of the picture that plays video now.
     * The sessions use it for clients that can receive video.
     */
    std::optional<Rect> videoArea() const;

    /** Get the shape of the mouse pointer. It is null before setCursor(). */
    std::shared_ptr<const CursorImage> cursor() const;

    /** Get the name of the computer. */
    std::string name() const;

    /**
     * Copy a part of the picture.
     * @param area  The part. Pixels that are not in the picture become black.
     * @param out   The destination, with no padding between the rows.
     */
    void copy(const Rect& area, std::span<Pixel> out) const;

    /** The parts of the screen that can change. */
    enum class Change { Picture, Layout, Cursor, Name };

    /** Receives the changes. The functions must return quickly. */
    class Observer {
    public:
        virtual ~Observer() = default;

        /**
         * A part of the screen changed. Call the functions of the screen for the new values.
         * @param change  The part.
         * @param damage  The changed areas, for Change::Picture.
         */
        virtual void onScreenChanged(Change change, std::span<const Rect> damage) = 0;
    };

    /**
     * Start to send the changes to an observer.
     * @param observer  The observer. Call unsubscribe() before you delete it.
     */
    void subscribe(Observer& observer);

    /**
     * Stop to send the changes. No call to the observer is active after this function.
     * @param observer  The observer.
     */
    void unsubscribe(Observer& observer);

private:
    /**
     * Copy an area of one cell, and find the pixels that changed.
     * @param pixels  The first pixel of the source picture.
     * @param stride  The number of pixels from one source row to the next.
     * @param area    The area. Its width is 64 pixels or less.
     * @return The changed part of the area. It can be empty.
     */
    Rect copyChanged(const Pixel* pixels, std::ptrdiff_t stride, const Rect& area);

    /**
     * Tell if an area has many colors, as a photo. The caller has the lock.
     * @param area  The area.
     */
    bool isPhoto(const Rect& area) const;

    /**
     * Tell all of the observers about a change.
     * @param change  The part of the screen.
     * @param damage  The changed areas.
     */
    void notify(Change change, std::span<const Rect> damage = {});

    mutable std::mutex mutex_;  ///< Protects the five values below.
    Framebuffer picture_;
    std::vector<Monitor> monitors_;
    std::shared_ptr<const CursorImage> cursor_;
    std::string name_;
    std::unique_ptr<VideoFinder> video_;
    const Clock clock_;

    std::mutex observersMutex_;
    std::vector<Observer*> observers_;
};

}  // namespace solidvnc::rfb
