// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "pdu.h"
#include "redirection.h"
#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/fair_mutex.h"
#include "solidvnc/base/session.h"
#include "solidvnc/base/stream.h"
#include "solidvnc/rdp/options.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::rdp {

/** One message of the outer layer. */
struct Packet {
    bool fast = false;       ///< True for the short format, which has no MCS layer.
    std::uint8_t flags = 0;  ///< The first byte of the short format.
    ByteView data;           ///< The contents, which are correct until the next call.
};

/**
 * The data path of an RDP session: the encryption, and the packets in it.
 *
 * One thread receives. All threads can send.
 */
class Transport {
public:
    /**
     * Use a network connection.
     * @param network  The connection.
     */
    explicit Transport(std::unique_ptr<Stream> network);

    /**
     * Select the security method with the server, start the encryption, and
     * sign in if the server uses NLA.
     * @param listener     Gives the decisions of the user.
     * @param host         The name of the server.
     * @param options      The settings.
     * @param credentials  The credentials of the user. If there are none, the
     *                     function asks for them, and the session also needs them.
     * @param redirection  The message of the server that sent the client to this one, or null.
     */
    void secure(SessionListener& listener, const std::string& host, const ClientOptions& options,
                std::optional<Credentials>& credentials, const Redirection* redirection = nullptr);

    /** Get the security method that the server selected, as a number of the protocol. */
    std::uint32_t protocol() const noexcept { return protocol_; }

    /** Wait for a packet. */
    Packet receive();

    /** Tell if receive() can possibly continue without the network. */
    bool buffered() const noexcept { return reader_.buffered() > 0; }

    /**
     * Send a message in the long format.
     * @param data  The MCS message.
     */
    void send(ByteView data);

    /**
     * Send bytes that already have a header.
     * @param packet  The full packet.
     */
    void sendPacket(ByteView packet);

    /** Stop the connection. Any thread can call this function. */
    void shutdown() noexcept { network_->shutdown(); }

private:
    /**
     * Ask the server for a security method, and set protocol_.
     * @param redirection  The message of the server that sent the client to this one, or null.
     */
    void negotiate(const Redirection* redirection);

    std::unique_ptr<Stream> network_;
    std::unique_ptr<tls::TlsStream> secure_;
    Stream* active_;
    ByteReader reader_;
    FairMutex sendMutex_;
    std::uint32_t protocol_ = 0;
};

}  // namespace solidvnc::rdp
