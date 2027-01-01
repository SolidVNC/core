// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <span>

#include "little_endian.h"
#include "solidvnc/base/byte_reader.h"

namespace solidvnc::ica {

/** The commands that this client uses. docs/ica.md has the full list. */
enum Command : std::uint8_t {
    kTerminate = 0x05,
    kOneKey = 0x0A,
    kKeys = 0x0B,
    kOneMouseEvent = 0x0D,
    kMouseEvents = 0x0E,
    kBeep = 0x1B,
    kChannelByte = 0x2F,
    kChannelData = 0x30,
    kLongChannelData = 0x31,
    kPictureAnswer = 0x3A,
    kCredentials = 0x44,
};

/** The virtual channel for the picture. */
constexpr std::uint8_t kPictureChannel = 9;

/**
 * Make a command that has its length in two bytes.
 * @param command  The command.
 * @param data     The data.
 */
Bytes makeCommand(Command command, const Bytes& data);

/** Receives the commands that are not for the picture. */
class CommandListener {
public:
    virtual ~CommandListener() = default;

    /** The server made a sound signal. */
    virtual void onBeep() = 0;

    /** The server asks for the user name and the password. */
    virtual void onCredentialsRequest() = 0;
};

/** Gives the data of the picture channel, and uses the other commands of the server. */
class PictureStream final : public InputStream {
public:
    /**
     * Make the stream.
     * @param commands  The commands of the server.
     * @param listener  Receives the other commands.
     */
    PictureStream(InputStream& commands, CommandListener& listener)
        : reader_(commands), listener_(listener) {}

    /**
     * Read some data of the picture.
     * @param out  The destination.
     * @throws ServerClosedError  The server ended the session.
     */
    std::size_t readSome(std::span<std::uint8_t> out) override;

private:
    /** Read the start of a command, or all of a command that is not for the picture. */
    void readCommand();

    ByteReader reader_;
    CommandListener& listener_;
    std::size_t left_ = 0;  ///< The number of bytes of the picture in this command.
};

}  // namespace solidvnc::ica
