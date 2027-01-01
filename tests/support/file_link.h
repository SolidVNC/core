// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A client and a server in memory that send files to each other.
#pragma once

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "pipe.h"
#include "solidvnc/files/file_exchange.h"
#include "solidvnc/files/local_files.h"
#include "solidvnc/rfb/client_session.h"
#include "solidvnc/rfb/server_session.h"

namespace solidvnc::test {

/** The listener of a client that trusts all servers. */
struct ClientEvents : FileExchangeEvents<SessionListener> {
    bool onIdentity(const ServerIdentity&) override { return true; }
};

/** The listener of a server that permits all users. */
struct ServerEvents : FileExchangeEvents<rfb::ServerListener> {
    rfb::Decision onSignIn(const rfb::SignInAttempt&) override { return rfb::Decision::accept(); }
};

/** One side of a connection. */
template <class Events>
class Side final : public Events, private FileExchangeListener {
public:
    /**
     * Make the exchange.
     * @param desk    Reads and writes the files.
     * @param source  The name of the other side.
     */
    Side(std::unique_ptr<FileDesk> desk, std::string source)
        : source_(std::move(source)), exchange(std::move(desk), *this) {}

    /** Connect the session, and operate it until its end. */
    template <class Session>
    void run(Session& session, PeerFiles& files, bool automatic) {
        this->joinFiles(exchange, files, source_, automatic);
        session.run();
        this->leaveFiles();
    }

    /**
     * Wait until the transfers have a property.
     * @param matches  Examines the list.
     * @return False after one minute.
     */
    bool waitFor(const std::function<bool(const std::vector<FileTransfer>&)>& matches) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::minutes(1), [&] { return matches(exchange.transfers()); });
    }

    /**
     * Wait until there is a number of transfers, and all of them have a step.
     * @param count  The number.
     * @param step   The step.
     */
    bool waitFor(std::size_t count, TransferStep step) {
        return waitFor([&](const std::vector<FileTransfer>& list) {
            return list.size() == count &&
                   std::ranges::all_of(list, [&](const FileTransfer& item) { return item.step == step; });
        });
    }

    /**
     * Send a file or a folder.
     * @param path  The path.
     */
    void send(const std::string& path) {
        for (const FileToSend& file : filesToSend(path)) exchange.send(this->filePeer(), file);
    }

    /** Get the print jobs that came, in their sequence. */
    std::vector<FileTransfer> printJobs() {
        const std::scoped_lock lock(mutex_);
        return printJobs_;
    }

private:
    void onPrintJob(const FileTransfer& job) override {
        const std::scoped_lock lock(mutex_);
        printJobs_.push_back(job);
    }
    void onTransfersChanged() override {
        const std::scoped_lock lock(mutex_);
        changed_.notify_all();
    }

    std::string source_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<FileTransfer> printJobs_;

public:
    FileExchange exchange;
};

/**
 * Wait for a condition that has no event.
 * @param condition  Tells if the condition is true.
 * @return False after one minute.
 */
inline bool eventually(const std::function<bool()>& condition) {
    for (int i = 0; i < 6000; ++i) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

/** The certificate of the server. */
inline const tls::Credentials& credentials() {
    static const tls::Credentials value = tls::Credentials::generate("test");
    return value;
}

/** A client and a server that can send files. */
class Link {
public:
    /**
     * Start the two sides.
     * @param client     The client.
     * @param server     The server.
     * @param automatic  True if the client accepts all files. The server always does this.
     */
    Link(Side<ClientEvents>& client, Side<ServerEvents>& server, bool automatic = true)
        : screen_({16, 16}, "test") {
        rfb::ServerOptions serverOptions;
        serverOptions.acceptNoPassword = true;
        serverOptions.acceptUserName = false;
        rfb::ClientOptions clientOptions;
        clientOptions.features = serverOptions.features = Feature::FilesToClient | Feature::FilesToServer | Feature::Printing;
        auto [clientEnd, serverEnd] = makePipe();
        server_ = std::make_unique<rfb::ServerSession>(std::move(serverEnd), screen_, credentials(), server,
                                                       serverOptions);
        client_ = std::make_unique<rfb::ClientSession>(std::move(clientEnd), client, clientOptions);
        serverThread_ = std::thread([this, &server] { server.run(*server_, server_->files(), true); });
        clientThread_ =
            std::thread([this, &client, automatic] { client.run(*client_, *client_->files(), automatic); });
        static_cast<void>(eventually([this] { return has(client_->features(), Feature::FilesToServer); }));
    }
    ~Link() {
        client_->stop();
        clientThread_.join();
        serverThread_.join();
    }

    /** Get the session of the server. */
    rfb::ServerSession& server() { return *server_; }

    /** Get the session of the client. */
    Session& client() { return *client_; }

private:
    rfb::ServerScreen screen_;
    std::unique_ptr<rfb::ServerSession> server_;
    std::unique_ptr<rfb::ClientSession> client_;
    std::thread serverThread_;
    std::thread clientThread_;
};

}  // namespace solidvnc::test
