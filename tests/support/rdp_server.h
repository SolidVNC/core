// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <string>
#include <utility>

#include "desktop.h"
#include "pdu.h"
#include "solidvnc/base/framebuffer.h"
#include "solidvnc/base/session.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::test {

/** The color bits that an RDP server can use. */
inline constexpr int kRdpColorBits[] = {8, 15, 16, 24, 32};

/** The channel of the session of RdpServer. */
inline constexpr std::uint16_t kRdpChannel = 1003;

/** The first virtual channel of RdpServer, for the clipboard. */
inline constexpr std::uint16_t kRdpClipboard = 1004;

/** The next virtual channel of RdpServer. It carries the dynamic channels. */
inline constexpr std::uint16_t kRdpDynamic = 1005;

/** The virtual channel of RdpServer for the sound. */
inline constexpr std::uint16_t kRdpSound = 1006;

/**
 * Get the messages that a client sent on a virtual channel.
 * @param client   The data of a PlainRdpSession.
 * @param channel  The channel.
 * @throws std::logic_error  The parts of a message are not correct.
 */
std::vector<rdp::Bytes> virtualMessages(rdp::ByteView client, std::uint16_t channel);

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
     * @param sound      True if the client asks for the sound.
     */
    RdpServer(Size size, int colorBits, bool sound = false);

    /** Send the settings again, for example with a new size. */
    RdpServer& activate(Size size);

    /**
     * Send a message on the channel of the session.
     * @param message  The message.
     */
    RdpServer& send(const rdp::PduWriter& message);

    /**
     * Send a message on a virtual channel.
     * @param channel  The channel.
     * @param message  The message.
     * @param part     The maximum size of a part.
     */
    RdpServer& sendVirtual(std::uint16_t channel, rdp::ByteView message, std::size_t part = 1600);

    /**
     * Send a message of the clipboard.
     * @param type      The type.
     * @param flags     The flags.
     * @param contents  The contents.
     */
    RdpServer& sendClipboard(std::uint16_t type, std::uint16_t flags, rdp::ByteView contents);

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
     * Add data of a channel.
     * @param channel  The channel.
     * @param data     The data.
     */
    void addData(std::uint16_t channel, rdp::ByteView data);

    /**
     * Add a message in the long format.
     * @param message  The MCS message.
     */
    void add(rdp::ByteView message);

    rdp::Bytes data_;
    int colorBits_;
};

/**
 * Make the answer of a server about its security.
 * @param type   2 to accept a method, or 3 to refuse all of them.
 * @param value  The method, or the cause.
 */
rdp::Bytes securityAnswer(std::uint8_t type, std::uint8_t value);

/** What a client sent to serveSecurely(). */
struct ClientStart {
    rdp::Bytes request;  ///< The first message, without encryption.
    rdp::Bytes data;     ///< The encrypted data.
};

/**
 * Operate the server side of a connection with TLS, until the client sent its start.
 * @param stream       The connection.
 * @param credentials  The certificate.
 * @param answer       The answer to the first message.
 * @param data         The data that the server sends after the encryption started.
 * @param wanted       The number of bytes from the client to wait for.
 */
ClientStart serveSecurely(Stream& stream, const tls::Credentials& credentials,
                          const rdp::Bytes& answer, const rdp::Bytes& data,
                          std::size_t wanted = 1000);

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

    Feature features() const noexcept override { return desktop_.features(); }

protected:
    void open() override { desktop_.open({"DOMAIN\\user", "password"}); }
    void step() override { desktop_.step(); }
    void interrupt() noexcept override { transport_.shutdown(); }
    void doSendKey(std::uint32_t keysym, bool down) override { desktop_.sendKey(keysym, down); }
    void doSendPointer(Point position, std::uint8_t buttons) override {
        desktop_.sendPointer(position, buttons);
    }
    void doSendClipboard(std::string_view text) override { desktop_.sendClipboard(text); }
    void doRequestDesktopSize(Size size) override { desktop_.requestSize(size); }

private:
    rdp::Transport transport_;
    rdp::Desktop desktop_;
};

}  // namespace solidvnc::test
