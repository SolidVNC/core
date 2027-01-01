// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <initializer_list>
#include <utility>

#include "bulk.h"
#include "rdp_server.h"

namespace solidvnc::test {

/** The encodings of the graphics pipeline. */
enum class GraphicsEncoding {
    Plain = 0,
    RemoteFx = 3,
    Clear = 8,
    Progressive = 9,
    Planar = 10,
};

/** The encodings that this file can use for a full picture. */
inline constexpr std::pair<const char*, GraphicsEncoding> kGraphicsEncodings[] = {
    {"plain", GraphicsEncoding::Plain},       {"remotefx", GraphicsEncoding::RemoteFx},
    {"clear", GraphicsEncoding::Clear},       {"progressive", GraphicsEncoding::Progressive},
    {"planar", GraphicsEncoding::Planar},
};

/** The number that the next message of the graphics pipeline has for its type. */
enum class GraphicsCommand : std::uint16_t {
    DrawPicture = 1,
    DrawProgressive = 2,
    DeleteProgressive = 3,
    Fill = 4,
    CopySurface = 5,
    Store = 6,
    Restore = 7,
    RemoveStored = 8,
    CreateSurface = 9,
    DeleteSurface = 10,
    StartFrame = 11,
    EndFrame = 12,
    ResetScreen = 14,
    ShowSurface = 15,
};

/** The server side of the graphics pipeline. Each function adds data to an RdpServer. */
class GraphicsServer {
public:
    /**
     * Open the channel, and make a surface with the number 1 for the full screen.
     * @param server  Receives the data. It must exist longer than this object.
     * @param size    The size of the screen.
     */
    GraphicsServer(RdpServer& server, Size size);

    /**
     * Send a message.
     * @param command  The type.
     * @param values   The contents, as numbers with 16 bits.
     * @param data     More contents.
     */
    GraphicsServer& send(GraphicsCommand command, std::initializer_list<int> values,
                         rdp::ByteView data = {});

    /**
     * Send data of one of the encodings.
     * @param surface   The number of the surface.
     * @param encoding  The encoding. It is not the progressive one.
     * @param area      The area on the surface.
     * @param data      The data.
     */
    GraphicsServer& drawData(int surface, int encoding, const Rect& area, rdp::ByteView data);

    /**
     * Send data of progressive RemoteFX.
     * @param surface  The number of the surface.
     * @param data     The data.
     * @param number   The number of the picture. It changes nothing for a client.
     */
    GraphicsServer& drawProgressive(int surface, rdp::ByteView data, int number = 0);

    /**
     * Encode a picture, and send it as one frame to surface 1.
     * @param picture   The picture.
     * @param encoding  The encoding.
     */
    GraphicsServer& draw(const Framebuffer& picture, GraphicsEncoding encoding);

    /** Start a frame. */
    GraphicsServer& start();

    /** End a frame. */
    GraphicsServer& end();

private:
    RdpServer& server_;
    BulkEncoder bulk_;
    int frame_ = 0;
};

/**
 * Get the pixels of a picture as the bytes that a server sends.
 * @param picture  The picture.
 */
rdp::Bytes pixelBytes(const Framebuffer& picture);

}  // namespace solidvnc::test
