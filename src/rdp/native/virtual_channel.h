// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The virtual channels of RDP. Each one carries the data of one function, for
// example the clipboard, next to the channel of the session.
#pragma once

#include <mutex>
#include <string_view>

#include "pdu.h"

namespace solidvnc::rdp {

class Transport;
struct ChannelRequest;

/**
 * One virtual channel. It divides the messages into parts and joins them
 * again. A subclass uses the messages.
 *
 * One thread receives. All threads can send.
 */
class VirtualChannel {
public:
    VirtualChannel(const VirtualChannel&) = delete;
    VirtualChannel& operator=(const VirtualChannel&) = delete;
    virtual ~VirtualChannel() = default;

    /** Tell the server what this channel needs. */
    ChannelRequest request() const noexcept;

    /** Get the number of the channel, or 0 if the server does not have it. */
    std::uint16_t id() const noexcept { return id_; }

    /**
     * Start to use the channel.
     * @param user  The user number of the client.
     * @param id    The number of the channel, or 0 if the server does not have it.
     */
    void open(std::uint16_t user, std::uint16_t id) noexcept;

    /**
     * Use one part of a message.
     * @param in  The data from the channel.
     */
    void receive(PduReader in);

protected:
    /**
     * Make a channel.
     * @param transport   The connection. It must exist longer than this object.
     * @param name        The name, with a maximum of 7 characters.
     * @param maxMessage  The maximum size of a message of the server. The
     *                    channel ignores a longer one.
     * @param showsFlags  True if the program of the server gets the flags of
     *                    each part. Only the clipboard has this.
     */
    VirtualChannel(Transport& transport, std::string_view name, std::size_t maxMessage,
                   bool showsFlags = false)
        : transport_(transport), name_(name), maxMessage_(maxMessage), showsFlags_(showsFlags) {}

    /**
     * Use a complete message.
     * @param in  The message.
     */
    virtual void useMessage(PduReader in) = 0;

    /**
     * Send a message.
     * @param message  The message.
     */
    void send(ByteView message);

private:
    Transport& transport_;
    std::string_view name_;
    std::size_t maxMessage_;
    bool showsFlags_;
    std::uint16_t user_ = 0;
    std::uint16_t id_ = 0;
    Bytes parts_;          ///< The first parts of a message that is not complete.
    bool ignore_ = false;  ///< The message is too long.
    std::mutex sendMutex_;  ///< Keeps the parts of a message together.
};

/** A channel that the client only asks for. It ignores all messages. */
class UnusedChannel final : public VirtualChannel {
public:
    /**
     * Make a channel.
     * @param transport  The connection. It must exist longer than this object.
     * @param name       The name, with a maximum of 7 characters.
     */
    UnusedChannel(Transport& transport, std::string_view name) : VirtualChannel(transport, name, 0) {}

protected:
    void useMessage(PduReader in) override { static_cast<void>(in); }
};

}  // namespace solidvnc::rdp
