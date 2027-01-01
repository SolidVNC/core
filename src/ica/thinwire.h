// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <vector>

#include "little_endian.h"
#include "solidvnc/base/framebuffer.h"
#include "solidvnc/base/session.h"
#include "wire_reader.h"

namespace solidvnc::ica {

/** The memory for pictures that the client offers to the server, in bytes. */
constexpr std::size_t kCacheSize = 3 * 1024 * 1024;

/** Receives the events of a Thinwire decoder. */
class ThinwireListener {
public:
    virtual ~ThinwireListener() = default;

    /**
     * The server selected the size of the screen.
     * @param size  The size.
     */
    virtual void onScreen(Size size) = 0;

    /**
     * The mouse pointer has a new shape.
     * @param pointer  The shape.
     */
    virtual void onPointer(const CursorImage& pointer) = 0;

    /**
     * The decoder has an answer for the server.
     * @param answer  The data of the answer.
     */
    virtual void onAnswer(const Bytes& answer) = 0;
};

/**
 * The base class of the two generations of the picture format. Each one has
 * its own commands and its own screen.
 */
class PictureDecoder {
public:
    virtual ~PictureDecoder() = default;

    /**
     * Do a command.
     * @param number  The command number. The reader is at the data of the command.
     * @throws ProtocolError  The command is not known, or its data is not correct.
     */
    virtual void run(int number) = 0;

    /** Tell if the picture changed after the last call of render(). */
    virtual bool damaged() const noexcept = 0;

    /**
     * Draw the changes in the picture of the session.
     * @param picture  The picture. It must have the size of the screen.
     * @return The areas that changed.
     */
    virtual std::vector<Rect> render(Framebuffer& picture) = 0;
};

/**
 * Get a pixel of a pointer that only has the two Windows masks.
 * @param keep    The bit of the first mask.
 * @param invert  The bit of the second mask.
 * @return A pixel for CursorImage. With the two bits, Windows inverts the
 *         screen. Black is visible on most text.
 */
constexpr Pixel maskedPixel(bool keep, bool invert) {
    constexpr Pixel kBlack = 0xFF000000;
    if (invert) return keep ? kBlack : 0xFFFFFFFF;
    return keep ? 0 : kBlack;
}

/**
 * Decodes the picture channel of a Citrix server (Thinwire). The server
 * selects the generation of the format with its first command.
 */
class Thinwire {
public:
    /**
     * Make a decoder.
     * @param channel   The data of the picture channel.
     * @param listener  Receives the events.
     */
    Thinwire(InputStream& channel, ThinwireListener& listener);

    /** Read one command and do it. */
    void step();

    /** Tell if the picture changed after the last call of render(). */
    bool damaged() const noexcept { return active_->damaged(); }

    /**
     * Draw the changes in the picture of the session.
     * @param picture  The picture. It must have the size of the screen.
     * @return The areas that changed.
     */
    std::vector<Rect> render(Framebuffer& picture) { return active_->render(picture); }

private:
    WireReader reader_;
    std::unique_ptr<PictureDecoder> palette_;
    std::unique_ptr<PictureDecoder> color_;
    PictureDecoder* active_;
};

}  // namespace solidvnc::ica
