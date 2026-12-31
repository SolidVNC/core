// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "clipboard.h"

#include <winpr/user.h>

#include "solidvnc/base/unicode.h"

namespace solidvnc::rdp {
namespace {

/**
 * Add one UTF-16 unit, with the low byte first.
 * @param out   The destination.
 * @param unit  The unit.
 */
void putUnit(std::vector<std::uint8_t>& out, char32_t unit) {
    out.push_back(static_cast<std::uint8_t>(unit));
    out.push_back(static_cast<std::uint8_t>(unit >> 8));
}

}  // namespace

std::vector<std::uint8_t> toWindowsText(std::string_view text) {
    std::vector<std::uint8_t> out;
    out.reserve(text.size() * 2 + 2);
    char32_t last = 0;
    for (const wchar_t wide : utf8ToWide(text)) {
        const char32_t c = static_cast<char32_t>(wide);
        if (c == U'\n' && last != U'\r') putUnit(out, U'\r');
        if (c >= 0x10000) {
            putUnit(out, 0xD800 + ((c - 0x10000) >> 10));
            putUnit(out, 0xDC00 + ((c - 0x10000) & 0x3FF));
        } else {
            putUnit(out, c);
        }
        last = c;
    }
    putUnit(out, 0);
    return out;
}

std::string fromWindowsText(const std::uint8_t* data, std::size_t size) {
    std::wstring text;
    text.reserve(size / 2);
    for (std::size_t i = 0; i + 1 < size; i += 2) {
        const auto unit = static_cast<wchar_t>(data[i] | data[i + 1] << 8);
        if (unit == 0) break;
        if (unit == L'\n' && !text.empty() && text.back() == L'\r') text.pop_back();
        text += unit;
    }
    return wideToUtf8(text);
}

void Clipboard::attach(CliprdrClientContext* channel) noexcept {
    channel_ = channel;
    ready_ = false;
    if (channel == nullptr) return;
    channel->custom = this;
    channel->MonitorReady = onReady;
    channel->ServerFormatList = onFormats;
    channel->ServerFormatDataRequest = onRequest;
    channel->ServerFormatDataResponse = onData;
}

void Clipboard::send(std::string_view text) {
    if (!ready_) return;
    offered_ = toWindowsText(text);
    static_cast<void>(offerFormats());
}

UINT Clipboard::offerFormats() {
    CLIPRDR_FORMAT format{CF_UNICODETEXT, nullptr};
    CLIPRDR_FORMAT_LIST list{};
    list.common.msgType = CB_FORMAT_LIST;
    list.numFormats = offered_.empty() ? 0 : 1;
    list.formats = &format;
    return channel_->ClientFormatList(channel_, &list);
}

UINT Clipboard::onReady(CliprdrClientContext* channel, const CLIPRDR_MONITOR_READY*) {
    Clipboard& self = of(channel);
    CLIPRDR_GENERAL_CAPABILITY_SET general{CB_CAPSTYPE_GENERAL, CB_CAPSTYPE_GENERAL_LEN,
                                           CB_CAPS_VERSION_2, CB_USE_LONG_FORMAT_NAMES};
    CLIPRDR_CAPABILITIES capabilities{};
    capabilities.cCapabilitiesSets = 1;
    capabilities.capabilitySets = reinterpret_cast<CLIPRDR_CAPABILITY_SET*>(&general);
    const UINT result = channel->ClientCapabilities(channel, &capabilities);
    if (result != CHANNEL_RC_OK) return result;
    self.ready_ = true;
    // The protocol wants a list at the start, also when it is empty.
    return self.offerFormats();
}

UINT Clipboard::onFormats(CliprdrClientContext* channel, const CLIPRDR_FORMAT_LIST* list) {
    CLIPRDR_FORMAT_LIST_RESPONSE response{};
    response.common.msgType = CB_FORMAT_LIST_RESPONSE;
    response.common.msgFlags = CB_RESPONSE_OK;
    const UINT result = channel->ClientFormatListResponse(channel, &response);
    if (result != CHANNEL_RC_OK) return result;
    for (UINT32 i = 0; i < list->numFormats; ++i) {
        if (list->formats[i].formatId != CF_UNICODETEXT) continue;
        CLIPRDR_FORMAT_DATA_REQUEST request{};
        request.common.msgType = CB_FORMAT_DATA_REQUEST;
        request.requestedFormatId = CF_UNICODETEXT;
        return channel->ClientFormatDataRequest(channel, &request);
    }
    return CHANNEL_RC_OK;
}

UINT Clipboard::onRequest(CliprdrClientContext* channel,
                          const CLIPRDR_FORMAT_DATA_REQUEST* request) {
    const std::vector<std::uint8_t>& text = of(channel).offered_;
    CLIPRDR_FORMAT_DATA_RESPONSE response{};
    response.common.msgType = CB_FORMAT_DATA_RESPONSE;
    if (request->requestedFormatId == CF_UNICODETEXT && !text.empty()) {
        response.common.msgFlags = CB_RESPONSE_OK;
        response.common.dataLen = static_cast<UINT32>(text.size());
        response.requestedFormatData = text.data();
    } else {
        response.common.msgFlags = CB_RESPONSE_FAIL;
    }
    return channel->ClientFormatDataResponse(channel, &response);
}

UINT Clipboard::onData(CliprdrClientContext* channel, const CLIPRDR_FORMAT_DATA_RESPONSE* data) {
    const Clipboard& self = of(channel);
    const bool correct = (data->common.msgFlags & CB_RESPONSE_OK) != 0 &&
                         data->requestedFormatData != nullptr;
    // Large text is not an attack. Ignore it and keep the connection.
    if (correct && data->common.dataLen <= self.maxBytes_) {
        self.receiver_(fromWindowsText(data->requestedFormatData, data->common.dataLen));
    }
    return CHANNEL_RC_OK;
}

}  // namespace solidvnc::rdp
