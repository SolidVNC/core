// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A small meeting service for the tests. It has no limits and no protection.
#pragma once

#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "meeting_messages.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/tcp_listener.h"
#include "solidvnc/p2p/meeting.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::test {

/** A meeting service on this computer. */
class MeetingService {
public:
    static constexpr const char* kPermanentCode = "abcdefgh234567ab";

    std::string accessKey = "-";       ///< The word that HELLO must have.
    std::string servers = "NEW,1";         ///< The word of the SERVERS message.
    bool silent = false;               ///< Give no answer to PING and CALL.

    ~MeetingService() {
        listener_.stop();
        acceptor_.join();
        disconnect();
        for (Link& link : links_) link.thread.join();
    }

    /** Get the settings for a computer. */
    p2p::MeetingOptions options() const {
        p2p::MeetingOptions result;
        result.service = {"127.0.0.1", listener_.port()};
        result.trust = [fingerprint = credentials_.identity().fingerprint](const ServerIdentity& identity) {
            return identity.fingerprint == fingerprint;
        };
        return result;
    }

    /** Close all connections. */
    void disconnect() {
        const std::scoped_lock lock(mutex_);
        for (Link& link : links_) link.tcp->shutdown();
    }

private:
    struct Link {
        std::unique_ptr<TcpStream> tcp;
        std::unique_ptr<tls::TlsStream> tls;
        std::thread thread;
    };

    /** Accept connections until the end. */
    void accept() {
        while (auto tcp = listener_.accept()) {
            const std::scoped_lock lock(mutex_);
            Link& link = links_.emplace_back();
            link.tcp = std::move(tcp);
            link.thread = std::thread([this, &link] {
                try {
                    link.tls = tls::TlsStream::accept(*link.tcp, credentials_);
                    serve(*link.tls);
                } catch (const std::exception&) {
                    // The computer closed the connection.
                }
                const std::scoped_lock guard(mutex_);
                std::erase_if(codes_, [&](const auto& item) { return item.second == link.tls.get(); });
                link.tcp->shutdown();
            });
        }
    }

    /**
     * Answer the messages of a computer.
     * @param stream  The connection.
     */
    void serve(Stream& stream) {
        p2p::MeetingReader reader(stream);
        while (const auto message = reader.next()) {
            const std::scoped_lock lock(mutex_);
            const p2p::MeetingMessage& words = *message;
            if (words[0] == "HELLO") {
                if (words.at(2) != accessKey) return p2p::writeMeetingMessage(stream, {"ERROR", "ACCESS"});
                p2p::writeMeetingMessage(stream, {"SERVERS", servers});
                p2p::writeMeetingMessage(stream, {"WELCOME"});
            } else if (words[0] == "WAIT") {
                codes_[kPermanentCode] = &stream;
                p2p::writeMeetingMessage(stream, {"WAITING", kPermanentCode});
            } else if (words[0] == "CODE") {
                std::erase_if(codes_, [](const auto& item) { return item.first != kPermanentCode; });
                const std::string code = words.at(1) == "NEW" ? std::to_string(++lastCode_) : "-";
                if (code != "-") codes_[code] = &stream;
                p2p::writeMeetingMessage(stream, {"CODE", code});
            } else if (silent) {
                continue;
            } else if (words[0] == "PING") {
                p2p::writeMeetingMessage(stream, {"PONG"});
            } else if (words[0] == "CALL") {
                const auto host = codes_.find(words.at(1));
                if (host == codes_.end()) return p2p::writeMeetingMessage(stream, {"ERROR", "UNKNOWN"});
                Stream& out = *host->second;
                const bool once = host->first != kPermanentCode;
                callers_[std::to_string(++lastCall_)] = &stream;
                p2p::writeMeetingMessage(out, {"CALL", std::to_string(lastCall_), once ? "ONCE" : "ALWAYS", words.at(2)});
                if (once) {
                    codes_.erase(host);
                    p2p::writeMeetingMessage(out, {"CODE", "-"});
                }
            } else if (words[0] == "ANSWER") {
                p2p::writeMeetingMessage(*callers_.at(words.at(1)), {"ANSWER", words.at(2)});
            } else if (words[0] == "REFUSE") {
                p2p::writeMeetingMessage(*callers_.at(words.at(1)), {"ERROR", "REFUSED"});
            }
        }
    }

    const tls::Credentials credentials_ = tls::Credentials::generate("meeting");
    TcpListener listener_{{"127.0.0.1", 0}};
    std::mutex mutex_;
    std::list<Link> links_;
    std::map<std::string, Stream*> codes_;    ///< The computer that waits with each code.
    std::map<std::string, Stream*> callers_;  ///< The client of each call.
    int lastCode_ = 123456788;
    int lastCall_ = 0;
    std::thread acceptor_{[this] { accept(); }};
};

}  // namespace solidvnc::test
