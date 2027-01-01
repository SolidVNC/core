// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <map>
#include <optional>

#include "../dynamic_channels.h"
#include "../screen.h"
#include "bulk.h"
#include "clear_codec.h"
#include "progressive.h"
#include "remote_fx.h"
#include "simple_decoders.h"

namespace solidvnc::rdp {

/**
 * The graphics pipeline (MS-RDPEGFX). The server draws on surfaces that are not
 * visible, and puts them on the screen. All changes of one frame become visible
 * at the same time.
 */
class GraphicsChannel final : public DynamicChannel {
public:
    /**
     * Make the channel.
     * @param channels   The object that carries the messages.
     * @param screen     The screen. It must exist longer than this object.
     * @param maxPixels  The maximum number of pixels of a surface.
     */
    GraphicsChannel(DynamicChannels& channels, Screen& screen, std::uint64_t maxPixels);

    void opened() override;
    void close() noexcept override;
    void useMessage(PduReader in) override;

private:
    enum class Command : std::uint16_t;

    /** A picture that the server draws on. */
    struct Surface {
        Framebuffer picture;
        std::optional<Point> position;  ///< The position on the screen, if it is visible.
        std::vector<Rect> damage;       ///< The areas that changed in this frame.
        /** The progressive pictures. The server gives a number to each of them, and deletes it. */
        std::map<std::uint32_t, ProgressiveDecoder> progressive;
    };

    /** A part of a surface that the server can use again. */
    struct Stored {
        Size size;
        std::vector<Pixel> pixels;
    };

    /**
     * Use one command.
     * @param command  The type.
     * @param in       The contents.
     */
    void useCommand(Command command, PduReader in);

    /**
     * Get a surface.
     * @param in  The number of the surface.
     */
    Surface& surface(PduReader& in);

    /**
     * Make a surface.
     * @param in  The number and the size.
     */
    void createSurface(PduReader in);

    /**
     * Use a new size of the screen.
     * @param in  The size.
     */
    void resetScreen(PduReader in);

    /**
     * Draw a picture of one of the encodings.
     * @param in  The message.
     */
    void drawPicture(PduReader in);

    /**
     * Draw a picture of progressive RemoteFX.
     * @param in  The message.
     */
    void drawProgressive(PduReader in);

    /**
     * Fill areas with one color.
     * @param in  The message.
     */
    void fillAreas(PduReader in);

    /**
     * Copy a part of a surface to a surface.
     * @param in  The message.
     */
    void copySurface(PduReader in);

    /**
     * Copy a part of a surface to the cache.
     * @param in  The message.
     */
    void store(PduReader in);

    /**
     * Copy a part of the cache to a surface.
     * @param in  The message.
     */
    void restore(PduReader in);

    /**
     * Remove a part of the cache.
     * @param slot  The number of the part.
     */
    void removeStored(std::uint16_t slot);

    /** Put the changes of the surfaces on the screen. */
    void showFrame();

    /**
     * Tell the server that a frame is on the screen.
     * @param frame  The number of the frame.
     */
    void confirmFrame(std::uint32_t frame);

    Screen& screen_;
    std::uint64_t maxPixels_;
    BulkDecoder bulk_;
    std::map<std::uint16_t, Surface> surfaces_;
    std::uint64_t surfacePixels_ = 0;
    std::map<std::uint16_t, Stored> stored_;
    std::uint64_t storedPixels_ = 0;
    std::uint32_t frames_ = 0;  ///< The number of complete frames.

    PlainSurfaceDecoder plain_;
    RemoteFxDecoder remoteFx_;
    ClearCodecDecoder clear_;
    PlanarSurfaceDecoder planar_;
};

}  // namespace solidvnc::rdp
