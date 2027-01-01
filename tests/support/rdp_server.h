// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <string>
#include <utility>

#include "desktop.h"
#include "pdu.h"
#include "solidvnc/base/framebuffer.h"
#include "solidvnc/base/session.h"
#include "transport.h"

namespace solidvnc::test {

/** The color bits that an RDP server can use. */
inline constexpr int kRdpColorBits[] = {8, 15, 16, 24, 32};

/** The channel of the session of RdpServer. */
inline constexpr std::uint16_t kRdpChannel = 1003;

/**
 * Get a palette with 3 bits for red and green, and 2 bits for blue.
 */
const rdp::Palette& testPalette();

/**
 * Change a picture to the colors that a number of bits has.
 * @param picture    The picture.
 * @param colorBits  The number of bits. testPalette() has the colors for 8 bits.
 */
Framebuffer reduceColors(const Framebuffer& picture, int colorBits);

/**
 * Compress a part of a picture as an RDP server does it: with run lengths, or
 * with the planar method for 32 bits.
 * @param picture    The picture, as the result of reduceColors().
 * @param area       The part.
 * @param colorBits  The number of bits.
 * @param compress   False to only write the color numbers.
 */
rdp::Bytes encodeBitmap(const Framebuffer& picture, const Rect& area, int colorBits,
                        bool compress = true);

/** Makes all of the data that an RDP server sends after the encryption started. */
class RdpServer {
public:
    /**
     * Start a session. The data contains the full handshake.
     * @param size       The size of the screen.
     * @param colorBits  The number of bits of the colors.
     */
    RdpServer(Size size, int colorBits);

    /** Send the settings again, for example with a new size. */
    RdpServer& activate(Size size);

    /**
     * Send a message on the channel of the session.
     * @param message  The message.
     */
    RdpServer& send(const rdp::PduWriter& message);

    /**
     * Send a data message.
     * @param type      The type.
     * @param contents  The contents.
     */
    RdpServer& sendData(rdp::ShareDataType type, const rdp::PduWriter& contents);

    /**
     * Send an update in the short format.
     * @param type      The type of the update.
     * @param contents  The contents.
     * @param part      The maximum size of a part. A longer update gets more parts.
     */
    RdpServer& sendFast(int type, rdp::ByteView contents, std::size_t part = 16000);

    /**
     * Send a picture in tiles of 64 x 64 pixels.
     * @param picture   The picture, as the result of reduceColors().
     * @param compress  False to send it without compression.
     */
    RdpServer& draw(const Framebuffer& picture, bool compress = true);

    /** Get the data. */
    const rdp::Bytes& data() const { return data_; }

private:
    /**
     * Add a message in the long format.
     * @param message  The MCS message.
     */
    void add(rdp::ByteView message);

    rdp::Bytes data_;
    int colorBits_;
};

/** An RDP session without the encryption. Only tests can use it. */
class PlainRdpSession final : public Session {
public:
    /**
     * Make a session.
     * @param stream    The connection, as RdpServer makes it.
     * @param listener  Receives the events.
     * @param options   The settings.
     */
    PlainRdpSession(std::unique_ptr<Stream> stream, SessionListener& listener,
                    const rdp::ClientOptions& options = {})
        : Session(listener),
          transport_(std::move(stream)),
          desktop_(transport_, listener, options, "server") {}

    Feature features() const noexcept override { return Feature::None; }

protected:
    void open() override { desktop_.open({"DOMAIN\\user", "password"}); }
    void step() override { desktop_.step(); }
    void interrupt() noexcept override { transport_.shutdown(); }
    void doSendKey(std::uint32_t keysym, bool down) override { desktop_.sendKey(keysym, down); }
    void doSendPointer(Point position, std::uint8_t buttons) override {
        desktop_.sendPointer(position, buttons);
    }

private:
    rdp::Transport transport_;
    rdp::Desktop desktop_;
};

}  // namespace solidvnc::test
