// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>

#include "virtual_channel.h"

namespace solidvnc::rdp {

/**
 * The clipboard of a session, for text only (MS-RDPECLIP).
 *
 * The two computers first tell that they have text. The other computer then
 * asks for it.
 */
class ClipboardChannel final : public VirtualChannel {
public:
    /** Receives the text from the server. */
    using Receiver = std::function<void(const std::string& text)>;

    /**
     * Make the clipboard.
     * @param transport  The connection. It must exist longer than this object.
     * @param receiver   Receives the text.
     * @param maxBytes   The maximum size of the UTF-16 text from the server.
     */
    ClipboardChannel(Transport& transport, Receiver receiver, std::uint32_t maxBytes);

    /** Tell if the server is ready to exchange text. Any thread can call this function. */
    bool ready() const noexcept { return ready_; }

    /**
     * Offer text to the server. Any thread can call this function.
     * @param text  The UTF-8 text.
     */
    void offer(std::string_view text);

protected:
    void useMessage(PduReader in) override;

private:
    enum class Type : std::uint16_t;

    /**
     * Send a message.
     * @param type      The type.
     * @param flags     The flags of the type.
     * @param contents  The contents.
     */
    void sendMessage(Type type, std::uint16_t flags, ByteView contents);

    /** Answer the message that starts the clipboard. */
    void start();

    /** Tell the server which data types this computer has. */
    void sendFormats();

    /**
     * Use the list of data types of the server, and ask for text.
     * @param in  The list.
     */
    void useFormats(PduReader in);

    /**
     * Send the text of this computer.
     * @param format  The data type that the server wants.
     */
    void sendText(std::uint32_t format);

    Receiver receiver_;
    std::uint32_t maxBytes_;
    std::atomic<bool> ready_{false};
    std::mutex mutex_;        ///< Protects the members below. Only the session changes longNames_.
    bool longNames_ = false;  ///< The server can use long names for the data types.
    Bytes offered_;           ///< The text of this computer.
};

}  // namespace solidvnc::rdp
