// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "graphics_server.h"

#include "clear_codec.h"
#include "remote_fx.h"

namespace solidvnc::test {

using namespace rdp;

namespace {

/** The number of the dynamic channel. */
constexpr std::uint8_t kChannel = 8;

/** The type of pixels without alpha values. */
constexpr std::uint8_t kPixelType = 0x20;

/**
 * Get the area of a full picture.
 * @param size  The size of the picture.
 */
Rect allOf(Size size) { return {0, 0, size.width, size.height}; }

}  // namespace

GraphicsServer::GraphicsServer(RdpServer& server, Size size) : server_(server) {
    using namespace std::string_view_literals;
    PduWriter create;
    create.add({0x10, kChannel}).text("Microsoft::Windows::RDS::Graphics\0"sv);
    server_.sendVirtual(kRdpDynamic, create.data());
    const PduWriter monitors = PduWriter().zeros(320);
    send(GraphicsCommand::ResetScreen, {size.width, 0, size.height, 0}, monitors.data());
    send(GraphicsCommand::CreateSurface, {1, size.width, size.height}, Bytes{kPixelType});
    send(GraphicsCommand::ShowSurface, {1, 0, 0, 0, 0, 0});
}

GraphicsServer& GraphicsServer::send(GraphicsCommand command, std::initializer_list<int> values,
                                     ByteView data) {
    PduWriter message;
    message.le16(static_cast<std::uint32_t>(command)).le16(0);
    message.le32(static_cast<std::uint32_t>(8 + 2 * values.size() + data.size()));
    for (const int value : values) message.le16(static_cast<std::uint32_t>(value));
    message.add(data);
    const Bytes contents = bulk_.encode(message.data());
    constexpr std::size_t kPart = 1500;
    const ByteView all(contents);
    for (std::size_t start = 0; start < all.size(); start += kPart) {
        PduWriter part;
        if (start == 0) {  // The first part has the size of the message, with 4 bytes.
            part.add({0x28, kChannel}).le32(static_cast<std::uint32_t>(all.size()));
        } else {
            part.add({0x30, kChannel});
        }
        part.add(all.subspan(start, std::min(kPart, all.size() - start)));
        server_.sendVirtual(kRdpDynamic, part.data());
    }
    return *this;
}

GraphicsServer& GraphicsServer::drawData(int surface, int encoding, const Rect& area,
                                         ByteView data) {
    PduWriter rest;
    rest.u8(kPixelType);
    for (const int value : {area.x, area.y, area.x + area.width, area.y + area.height}) {
        rest.le16(static_cast<std::uint32_t>(value));
    }
    rest.le32(static_cast<std::uint32_t>(data.size())).add(data);
    return send(GraphicsCommand::DrawPicture, {surface, encoding}, rest.data());
}

GraphicsServer& GraphicsServer::drawProgressive(int surface, ByteView data, int number) {
    PduWriter rest;
    rest.u8(kPixelType).le32(static_cast<std::uint32_t>(data.size())).add(data);
    return send(GraphicsCommand::DrawProgressive, {surface, 9, number, 0}, rest.data());
}

GraphicsServer& GraphicsServer::draw(const Framebuffer& picture, GraphicsEncoding encoding) {
    const Rect area = allOf(picture.size());
    start();
    /** Send a picture that is not a progressive one. */
    const auto add = [&](const Bytes& data) {
        drawData(1, static_cast<int>(encoding), area, data);
    };
    switch (encoding) {
        case GraphicsEncoding::Plain: add(pixelBytes(picture)); break;
        case GraphicsEncoding::RemoteFx: add(encodeRemoteFx(picture, RunLengthMode::Three)); break;
        case GraphicsEncoding::Clear:
            add(ClearEncoder().encode(picture, ClearMethod::Columns));
            break;
        case GraphicsEncoding::Progressive:
            drawProgressive(1, ProgressiveEncoder(BandLayout::Extended).start(picture));
            break;
        case GraphicsEncoding::Planar: {
            // The bottom row of a usual bitmap comes first, but not here.
            Framebuffer turned;
            turned.resize(picture.size());
            for (int y = 0; y < area.height; ++y) {
                std::copy_n(picture.row(y), area.width, turned.row(area.height - 1 - y));
            }
            add(encodeBitmap(turned, area, 32));
            break;
        }
    }
    return end();
}

GraphicsServer& GraphicsServer::start() {
    return send(GraphicsCommand::StartFrame, {0, 0, ++frame_, 0});
}

GraphicsServer& GraphicsServer::end() { return send(GraphicsCommand::EndFrame, {frame_, 0}); }

Bytes pixelBytes(const Framebuffer& picture) {
    PduWriter out;
    for (int y = 0; y < picture.size().height; ++y) {
        for (int x = 0; x < picture.size().width; ++x) out.le32(picture.row(y)[x]);
    }
    return {out.data().begin(), out.data().end()};
}

}  // namespace solidvnc::test
