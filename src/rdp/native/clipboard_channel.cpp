// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "clipboard_channel.h"

#include <algorithm>
#include <utility>

#include "../windows_text.h"

namespace solidvnc::rdp {
namespace {

constexpr std::size_t kHeaderSize = 8;
constexpr std::uint16_t kSuccess = 1;
constexpr std::uint16_t kFailure = 2;
constexpr std::uint16_t kGeneralFunctions = 1;
constexpr std::uint32_t kLongNames = 2;
constexpr std::size_t kShortName = 32;  ///< The size of a name without kLongNames.

/** The smallest limit for a message. A list of data types needs this space. */
constexpr std::uint32_t kListSize = 64 * 1024;

}  // namespace

/** The types of the messages (MS-RDPECLIP 2.2.1). */
enum class ClipboardChannel::Type : std::uint16_t {
    Ready = 1,
    Formats = 2,
    FormatsAnswer = 3,
    DataRequest = 4,
    DataAnswer = 5,
    Functions = 7,
};

ClipboardChannel::ClipboardChannel(Transport& transport, Receiver receiver, std::uint32_t maxBytes)
    : VirtualChannel(transport, "cliprdr", kHeaderSize + std::max(maxBytes, kListSize),
                     true),
      receiver_(std::move(receiver)),
      maxBytes_(maxBytes) {}

void ClipboardChannel::offer(std::string_view text) {
    if (!ready_) return;
    {
        const std::scoped_lock lock(mutex_);
        offered_ = toWindowsText(text);
    }
    sendFormats();
}

void ClipboardChannel::useMessage(PduReader in) {
    const auto type = static_cast<Type>(in.u16());
    const std::uint16_t flags = in.u16();
    PduReader contents = in.part(in.u32());
    switch (type) {
        case Type::Functions: {
            // There is only one group of functions, and it has always the same size.
            contents.skip(4);
            if (contents.u16() != kGeneralFunctions) break;
            contents.skip(2 + 4);
            const std::scoped_lock lock(mutex_);
            longNames_ = (contents.u32() & kLongNames) != 0;
            break;
        }
        case Type::Ready: start(); break;
        case Type::Formats: useFormats(contents); break;
        case Type::DataRequest: sendText(contents.u32()); break;
        case Type::DataAnswer:
            if ((flags & kSuccess) && contents.left() <= maxBytes_) {
                receiver_(fromWindowsText(contents.rest()));
            }
            break;
        default: break;
    }
}

void ClipboardChannel::sendMessage(Type type, std::uint16_t flags, ByteView contents) {
    PduWriter out;
    out.le16(static_cast<std::uint32_t>(type)).le16(flags);
    out.le32(static_cast<std::uint32_t>(contents.size())).add(contents);
    send(out.data());
}

void ClipboardChannel::start() {
    constexpr std::uint16_t kGroupSize = 12;
    constexpr std::uint32_t kVersion = 2;
    PduWriter functions;
    functions.le16(1).le16(0);
    functions.le16(kGeneralFunctions).le16(kGroupSize).le32(kVersion).le32(kLongNames);
    sendMessage(Type::Functions, 0, functions.data());
    // The protocol wants a list at the start, also when it is empty.
    sendFormats();
    ready_ = true;
}

void ClipboardChannel::sendFormats() {
    PduWriter list;
    {
        const std::scoped_lock lock(mutex_);
        // A usual data type of Windows has no name.
        if (!offered_.empty()) list.le32(kUnicodeTextFormat).zeros(longNames_ ? 2 : kShortName);
    }
    sendMessage(Type::Formats, 0, list.data());
}

void ClipboardChannel::useFormats(PduReader in) {
    sendMessage(Type::FormatsAnswer, kSuccess, {});
    while (in.left() > 0) {
        if (in.u32() == kUnicodeTextFormat) {
            return sendMessage(Type::DataRequest, 0, PduWriter().le32(kUnicodeTextFormat).data());
        }
        if (longNames_) {
            while (in.u16() != 0) {}
        } else {
            in.skip(kShortName);
        }
    }
}

void ClipboardChannel::sendText(std::uint32_t format) {
    Bytes text;
    {
        const std::scoped_lock lock(mutex_);
        if (format == kUnicodeTextFormat) text = offered_;
    }
    sendMessage(Type::DataAnswer, text.empty() ? kFailure : kSuccess, text);
}

}  // namespace solidvnc::rdp
