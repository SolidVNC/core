// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <freerdp/client/cliprdr.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace solidvnc::rdp {

/**
 * Change UTF-8 text to the clipboard text of Windows: UTF-16, with CR LF at
 * the end of a line and a 0 at the end.
 * @param text  The UTF-8 text.
 */
std::vector<std::uint8_t> toWindowsText(std::string_view text);

/**
 * Change the clipboard text of Windows to UTF-8, with LF at the end of a line.
 * @param data  The bytes of the UTF-16 text. The text stops at a 0.
 * @param size  The number of bytes.
 */
std::string fromWindowsText(const std::uint8_t* data, std::size_t size);

/**
 * The clipboard channel of a session, for text only.
 *
 * The two computers first tell that they have text. The other computer then
 * asks for it. Use all functions in the thread of the session, but ready()
 * is safe in all threads.
 */
class Clipboard {
public:
    /** Receives the text from the server. It must not throw. */
    using Receiver = std::function<void(const std::string& text)>;

    /**
     * Make the clipboard.
     * @param receiver  Receives the text.
     * @param maxBytes  The maximum size of the UTF-16 text from the server.
     */
    Clipboard(Receiver receiver, std::uint32_t maxBytes)
        : receiver_(std::move(receiver)), maxBytes_(maxBytes) {}

    /**
     * Start to use a channel.
     * @param channel  The channel, or null after its end.
     */
    void attach(CliprdrClientContext* channel) noexcept;

    /** Tell if the server is ready to exchange text. */
    bool ready() const noexcept { return ready_; }

    /**
     * Offer text to the server.
     * @param text  The UTF-8 text.
     */
    void send(std::string_view text);

private:
    /** Tell the server which data types this computer has. */
    UINT offerFormats();

    /**
     * Get the object of a channel.
     * @param channel  The channel.
     */
    static Clipboard& of(CliprdrClientContext* channel) {
        return *static_cast<Clipboard*>(channel->custom);
    }

    // The messages from the server. The parameters are those of FreeRDP.
    static UINT onReady(CliprdrClientContext* channel, const CLIPRDR_MONITOR_READY*);
    static UINT onFormats(CliprdrClientContext* channel, const CLIPRDR_FORMAT_LIST* list);
    static UINT onRequest(CliprdrClientContext* channel, const CLIPRDR_FORMAT_DATA_REQUEST* request);
    static UINT onData(CliprdrClientContext* channel, const CLIPRDR_FORMAT_DATA_RESPONSE* data);

    Receiver receiver_;
    std::uint32_t maxBytes_;
    CliprdrClientContext* channel_ = nullptr;
    std::atomic<bool> ready_{false};
    std::vector<std::uint8_t> offered_;  ///< The text of this computer.
};

}  // namespace solidvnc::rdp
