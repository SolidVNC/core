// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/ica/framing.h"

#include <algorithm>
#include <span>
#include <stdexcept>

#include "solidvnc/base/error.h"

namespace solidvnc::ica {
namespace {

/** An ICA server sends these bytes again and again until the client answers. */
constexpr std::array<std::uint8_t, 6> kGreeting{0x7F, 0x7F, 'I', 'C', 'A', 0};

/** The position of the priority in the 16 bits of a header. */
constexpr int kPriorityShift = 14;

}  // namespace

std::array<std::uint8_t, 2> encodeHeader(const BufferHeader& header, HeaderStyle style) {
    if (header.length > kMaxBuffer) throw std::invalid_argument("The ICA buffer is too long.");
    if (style == HeaderStyle::Plain && header.priority != Priority::High) {
        throw std::invalid_argument("This ICA connection has no priorities.");
    }
    const int value = header.length | static_cast<int>(header.priority) << kPriorityShift;
    return {static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8)};
}

BufferHeader decodeHeader(const std::array<std::uint8_t, 2>& bytes, HeaderStyle style) {
    const int value = bytes[0] | bytes[1] << 8;
    BufferHeader header;
    if (style == HeaderStyle::Plain) {
        header.length = static_cast<std::uint16_t>(value);
    } else {
        header.length = static_cast<std::uint16_t>(value & ((1 << kPriorityShift) - 1));
        header.priority = static_cast<Priority>(value >> kPriorityShift);
    }
    if (header.length > kMaxBuffer) throw ProtocolError("The ICA server sent a buffer that is too long.");
    return header;
}

bool readGreeting(InputStream& stream) {
    std::array<std::uint8_t, kGreeting.size()> data{};
    std::size_t count = 0;
    while (count < data.size()) {
        const std::size_t got = stream.readSome(std::span(data).subspan(count));
        if (got == 0) return false;
        // Stop at the first different byte. Other servers possibly send only a short text.
        if (!std::equal(data.begin() + count, data.begin() + count + got,
                        kGreeting.begin() + count)) {
            return false;
        }
        count += got;
    }
    return true;
}

}  // namespace solidvnc::ica
