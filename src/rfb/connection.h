// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <mutex>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/fair_mutex.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::rfb {

/**
 * The data path of a VNC session. Encryption can start after the first
 * messages, and the path then goes through one more stream.
 */
class Connection {
public:
    /**
     * Use a network connection.
     * @param network  The connection.
     */
    explicit Connection(std::unique_ptr<Stream> network)
        : network_(std::move(network)), active_(network_.get()), reader_(*network_) {}

    /** Get the reader for the data from the other computer. */
    ByteReader& reader() noexcept { return reader_; }

    /**
     * Send one message. Any thread can call this function.
     * @param message  The message.
     */
    void send(const ByteWriter& message) {
        const std::scoped_lock lock(sendMutex_);
        active_->write(message.data());
    }

    /** Get the stream that an encrypted stream must use. */
    Stream& network() noexcept { return *network_; }

    /**
     * Use an encrypted stream for all of the data from now. Only the thread
     * of the session can call this function, before the sign-in is complete.
     * @param secure  The stream. It sends its data through network().
     */
    void protect(std::unique_ptr<Stream> secure) {
        const std::scoped_lock lock(sendMutex_);
        reader_.setSource(*secure);
        secure_ = std::move(secure);
        active_ = secure_.get();
    }

    /** Tell if the data has encryption. Call this function after the sign-in. */
    bool encrypted() const noexcept { return secure_ != nullptr; }

    /** Stop the connection. Any thread can call this function. */
    void shutdown() noexcept { network_->shutdown(); }

private:
    std::unique_ptr<Stream> network_;
    std::unique_ptr<Stream> secure_;
    Stream* active_;
    ByteReader reader_;
    FairMutex sendMutex_;
};

}  // namespace solidvnc::rfb
