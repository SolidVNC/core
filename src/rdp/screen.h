// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <vector>

#include "solidvnc/base/session.h"

namespace solidvnc::rdp {

/** The picture that the user sees. The bitmaps and the graphics pipeline draw on it. */
class Screen {
public:
    /**
     * Make an empty screen.
     * @param listener   Receives the changes. It must exist longer than this object.
     * @param maxPixels  The maximum number of pixels.
     */
    Screen(SessionListener& listener, std::uint64_t maxPixels)
        : listener_(listener), maxPixels_(maxPixels) {}

    /**
     * Change the size, and tell the listener.
     * @param size  The size.
     * @throws LimitError  The size is not permitted.
     */
    void resize(Size size) {
        if (size.area() == 0 || size.area() > maxPixels_) {
            throw LimitError("The screen of the server is too large.");
        }
        if (size == picture_.size()) return;
        damage_.clear();  // The areas are for the old size.
        picture_.resize(size);
        listener_.onLayoutChanged(size, {});
    }

    /** Get the size. */
    Size size() const noexcept { return picture_.size(); }

    /**
     * Draw a part of a picture.
     * @param pixels        The first pixel of the picture.
     * @param pictureWidth  The width of the picture.
     * @param area          The area on the screen. All of it must be on the screen.
     */
    void draw(const Pixel* pixels, int pictureWidth, const Rect& area) {
        for (int y = 0; y < area.height; ++y) {
            std::copy_n(pixels + static_cast<std::ptrdiff_t>(y) * pictureWidth, area.width,
                        picture_.row(area.y + y) + area.x);
        }
        damage_.push_back(area);
    }

    /** Give the changes to the listener. */
    void update() {
        if (damage_.empty()) return;
        listener_.onUpdate(picture_, damage_);
        damage_.clear();
        lastUpdate_ = Clock::now();
    }

    /** Tell if the listener got no changes for some time. */
    bool late() const {
        constexpr auto kMaxDelay = std::chrono::milliseconds(40);
        return Clock::now() - lastUpdate_ > kMaxDelay;
    }

private:
    using Clock = std::chrono::steady_clock;

    SessionListener& listener_;
    std::uint64_t maxPixels_;
    Framebuffer picture_;
    std::vector<Rect> damage_;
    Clock::time_point lastUpdate_;
};

}  // namespace solidvnc::rdp
