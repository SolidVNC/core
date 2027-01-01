// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The dynamic channels of RDP (MS-RDPEDYC). The server opens them during the
// session, in one virtual channel.
#pragma once

#include <atomic>
#include <map>
#include <string_view>
#include <vector>

#include "virtual_channel.h"

namespace solidvnc::rdp {

class DynamicChannels;

/** One dynamic channel. A subclass uses the messages. */
class DynamicChannel {
public:
    DynamicChannel(const DynamicChannel&) = delete;
    DynamicChannel& operator=(const DynamicChannel&) = delete;
    virtual ~DynamicChannel() = default;

    /** Get the name of the channel in the protocol. */
    std::string_view name() const noexcept { return name_; }

    /**
     * Start to use the channel.
     * @param id  The number that the server gave to the channel.
     */
    void open(std::uint32_t id) noexcept { id_ = id; }

    /** Get the size of the largest message that the client accepts. */
    std::size_t maxMessage() const noexcept { return maxMessage_; }

    /** The server knows that the channel is open. The client can send the first message now. */
    virtual void opened() {}

    /** The server closed the channel. */
    virtual void close() noexcept = 0;

    /**
     * Use a complete message.
     * @param in  The message.
     */
    virtual void useMessage(PduReader in) = 0;

protected:
    /** The usual size of the largest message that the client joins from its parts. */
    static constexpr std::size_t kUsualMessage = 128 * 1024;

    /**
     * Make a channel, and tell the other object about it.
     * @param channels    The object that carries the messages. It must exist
     *                    longer than this object.
     * @param name        The name.
     * @param maxMessage  The size of the largest message that the client accepts.
     */
    DynamicChannel(DynamicChannels& channels, std::string_view name,
                   std::size_t maxMessage = kUsualMessage);

    /**
     * Send a message. Any thread can call this function.
     * @param message  The message, with a maximum of 1 KB.
     */
    void send(ByteView message);

private:
    DynamicChannels& channels_;
    std::string_view name_;
    std::size_t maxMessage_;
    std::atomic<std::uint32_t> id_{0};
};

/** Opens the dynamic channels that the client has, and divides the data between them. */
class DynamicChannels final : public VirtualChannel {
public:
    /**
     * Make the channel that carries the others.
     * @param transport  The connection. It must exist longer than this object.
     */
    explicit DynamicChannels(Transport& transport);

protected:
    void useMessage(PduReader in) override;

private:
    friend class DynamicChannel;

    enum class Command : std::uint8_t;

    /** A channel that is open. */
    struct Open {
        DynamicChannel* channel = nullptr;
        std::size_t left = 0;  ///< The bytes that a message with more than one part needs.
        Bytes parts;           ///< The first parts of this message.
    };

    /**
     * Send a message of the dynamic channels.
     * @param command   The type.
     * @param id        The number of the channel.
     * @param contents  The contents.
     */
    void sendCommand(Command command, std::uint32_t id, ByteView contents);

    /**
     * Open a channel, or refuse it.
     * @param id  The number of the channel.
     * @param in  The name.
     */
    void create(std::uint32_t id, PduReader in);

    /**
     * Use the data of a channel.
     * @param id     The number of the channel.
     * @param total  The size of the full message, or 0 for a part that is not the first one.
     * @param data   The data.
     */
    void useData(std::uint32_t id, std::size_t total, ByteView data);

    std::vector<DynamicChannel*> known_;
    std::map<std::uint32_t, Open> open_;
};

}  // namespace solidvnc::rdp
