// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/ica.md describes the commands.
#include "commands.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "solidvnc/base/error.h"

namespace solidvnc::ica {
namespace {

constexpr int kByteLength = -1;  ///< The command has its length in one byte.
constexpr int kWordLength = -2;  ///< The command has its length in two bytes.

/** The number of data bytes for each command. */
constexpr int kLengths[] = {
    -2, -2, -2, -1, -2, -1, -2, 0,  0,  0,  1, -1, -2, 5,  -1, -2,  // 0x00
    1,  0,  3,  0,  1,  -1, -2, -1, -2, 5,  6, 4,  4,  1,  2,  1,   // 0x10
    1,  1,  1,  7,  7,  7,  7,  0,  0,  0,  0, 1,  1,  1,  1,  2,   // 0x20
    -1, -2, 3,  -1, -1, 1,  3,  1,  2,  -2, -2, -2, -2, -2, -2, -1,  // 0x30
    -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2,  // 0x40
};

}  // namespace

Bytes makeCommand(Command command, const Bytes& data) {
    Bytes out{command};
    putNumber(out, static_cast<std::uint32_t>(data.size()), 2);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

std::size_t PictureStream::readSome(std::span<std::uint8_t> out) {
    while (left_ == 0) readCommand();
    const auto data = reader_.takeSome(std::min(out.size(), left_));
    std::copy(data.begin(), data.end(), out.begin());
    left_ -= data.size();
    return data.size();
}

void PictureStream::readCommand() {
    const std::uint8_t command = reader_.u8();
    if (command >= std::size(kLengths)) {
        throw ProtocolError("The Citrix server sent an unknown command.");
    }
    std::size_t length = 0;
    if (kLengths[command] == kByteLength) {
        length = reader_.u8();
    } else if (kLengths[command] == kWordLength) {
        length = readU16(reader_.take(2));
    } else {
        length = static_cast<std::size_t>(kLengths[command]);
    }
    switch (command) {
        case kTerminate:
            throw ServerClosedError("The Citrix server ended the session.");
        case kBeep:
            listener_.onBeep();
            break;
        case kChannelByte:
        case kChannelData:
        case kLongChannelData:
            if (length > 0 && reader_.u8() == kPictureChannel) {
                left_ = length - 1;
                return;
            }
            if (length > 0) --length;
            break;
        case kCredentials:
            reader_.skip(std::exchange(length, 0));
            listener_.onCredentialsRequest();
            break;
        default:
            break;
    }
    reader_.skip(length);
}

}  // namespace solidvnc::ica
