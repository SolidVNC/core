// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "canvas.h"
#include "little_endian.h"
#include "solidvnc/ica/framing.h"

namespace solidvnc::test {

/** Makes the drawing commands of a Citrix server. Each function adds one item. */
class DrawScript {
public:
    /**
     * Add bytes.
     * @param values  The bytes.
     */
    DrawScript& bytes(std::initializer_list<int> values);

    /**
     * Add bytes.
     * @param values  The bytes.
     */
    DrawScript& bytes(std::span<const std::uint8_t> values);

    /**
     * Add a little-endian number.
     * @param value  The number.
     * @param count  The number of bytes.
     */
    DrawScript& number(std::uint32_t value, int count);

    /**
     * Add two numbers of 12 bits.
     * @param first   The first number.
     * @param second  The second number.
     */
    DrawScript& pair(int first, int second);

    /**
     * Add a position with a size. The position can use 11 and 10 bits.
     * @param area  The position and the size.
     */
    DrawScript& area(const Rect& area);

    /**
     * Add a clip area.
     * @param areas  The rectangles. Each one has all of its values.
     */
    DrawScript& clip(std::span<const Rect> areas);

    /**
     * Start a screen.
     * @param size    The size.
     * @param colors  16 or 256.
     */
    DrawScript& screen(Size size, int colors);

    /**
     * Fill an area with one color.
     * @param target  The area.
     * @param color   The color number. It must be less than 10.
     */
    DrawScript& fill(const Rect& target, int color);

    /**
     * Draw a picture with 8 bits for each pixel, in sections of complete rows.
     * @param picture  The picture.
     * @param at       The position.
     */
    DrawScript& picture(const ica::Raster& picture, Point at);

    /**
     * Draw letters of 8 x 8 pixels. The cache keeps each letter that is new.
     * @param text        The ASCII text.
     * @param at          The position of the first letter.
     * @param color       The text color.
     * @param background  The background color.
     */
    DrawScript& text(std::string_view text, Point at, int color, int background);

    /**
     * Start a command that draws lines.
     * @param flags  The flags of the command.
     * @param color  The color of the lines.
     * @param style  The data of the style.
     */
    DrawScript& lines(int flags, int color, std::initializer_list<int> style = {});

    /**
     * Add a point of a line that is in pixels.
     * @param point  The point.
     * @param last   True for the last point of a figure.
     */
    DrawScript& point(Point point, bool last = false);

    /** Get the commands. */
    const ica::Bytes& data() const { return data_; }

private:
    /**
     * Add the two colors of a text.
     * @param color       The text color.
     * @param background  The background color.
     */
    void textColors(int color, int background);

    ica::Bytes data_;
    bool deep_ = true;               ///< The screen has 256 colors.
    std::array<bool, 128> sent_{};  ///< The letters that the client has.
};

/**
 * Get the rows of a test letter. Each character has a different letter.
 * @param character  The character.
 */
std::array<std::uint8_t, 8> testLetter(char character);

/**
 * Use each command of the server one time or more.
 * @param size    The size of the screen. It must be 100 x 60 or larger.
 * @param colors  16 or 256.
 */
DrawScript drawEachCommand(Size size, int colors);

/** Compresses data as a Citrix server does. It is the opposite of ica::Expander. */
class Compressor {
public:
    /** Start with an empty dictionary. */
    Compressor() { reset(); }

    /** Remove all of the strings from the dictionary. */
    void reset();

    /**
     * Compress one packet.
     * @param data  The data.
     */
    ica::Bytes compress(std::span<const std::uint8_t> data);

private:
    std::map<std::string, int> codes_;  ///< The code of each string.
    int next_ = 0;
    int limit_ = 0;
    int bits_ = 0;
};

/** The key that the client must use with the data of IcaServer. */
inline constexpr std::uint8_t kTestKey = 0xA4;

/** Makes all of the data that a Citrix server sends. */
class IcaServer {
public:
    /** How the server changes its data. */
    struct Options {
        bool encrypt = false;  ///< Use the Basic encryption.
        bool compress = false;
        std::uint8_t key = kTestKey;  ///< The key that the client selects.
        ica::Priority priority = ica::Priority::High;  ///< The priority of each buffer.
    };

    /**
     * Start the data with the handshake.
     * @param options  The encryption and the compression.
     */
    explicit IcaServer(Options options);

    /**
     * Send commands in buffers of the usual size.
     * @param commands  The commands.
     */
    IcaServer& send(std::span<const std::uint8_t> commands);

    /**
     * Send the data of the picture channel.
     * @param drawing  The drawing commands.
     */
    IcaServer& draw(const DrawScript& drawing);

    /** Stop the encryption, as a server does after the sign-in. */
    IcaServer& stopEncryption();

    /** Get the data. */
    const ica::Bytes& data() const { return data_; }

private:
    /**
     * Send one buffer.
     * @param buffer  The buffer, without its length.
     */
    void sendBuffer(const ica::Bytes& buffer);

    /**
     * Encrypt bytes.
     * @param buffer  The bytes.
     */
    void encrypt(ica::Bytes& buffer);

    Options options_;
    Compressor compressor_;
    std::uint8_t chain_ = 0;
    bool encrypts_ = false;
    bool hasHeader_ = false;
    ica::Bytes data_;
};

}  // namespace solidvnc::test
