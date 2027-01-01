// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/p2p/direct_connection.h"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

#include "datagram_sockets.h"
#include "path_finder.h"
#include "solidvnc/base/error.h"
#include "transport.h"
#include "turn_tunnel.h"

namespace solidvnc::p2p {
namespace {

using std::chrono::milliseconds;
using std::chrono::seconds;

constexpr auto kSilence = seconds(40);      ///< The connection failed if the other computer says nothing for this time.
constexpr auto kLinger = seconds(2);        ///< The time to deliver the last data.
constexpr auto kLongestWait = seconds(10);
constexpr std::size_t kMaxTunnels = 16;
constexpr int kBatch = 64;                  ///< The packets to receive before the next ones are sent.

}  // namespace

/** Operates the sockets in a thread of its own. */
class DirectConnection::Worker {
public:
    /**
     * Start the thread.
     * @param role     The side.
     * @param options  The settings.
     */
    Worker(DirectRole role, DirectOptions options)
        : role_(role), options_(std::move(options)), thread_([this] { run(); }) {}

    ~Worker() {
        shutdown();
        thread_.join();
    }

    /** Refer to DirectConnection::offer(). */
    std::string offer() {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return gathered_ || failed(); });
        throwFailure();
        own_ = finder_->offer();
        wake();  // The port must stay open until connect().
        return own_->toText();
    }

    /**
     * Refer to DirectConnection::connect().
     * @param text  The offer.
     */
    void connect(std::string_view text) {
        Offer other = Offer::parse(text);
        std::unique_lock lock(mutex_);
        if (!own_) throw NetworkError("The connection data of this computer is missing.");
        throwFailure();
        transport_.emplace(own_->token, other.token);
        connectEnd_ = Clock::now() + options_.timeout;
        finder_->start(std::move(other), role_ == DirectRole::Client, Clock::now());
        wake();
        changed_.wait(lock, [&] { return finder_->connected() || failed(); });
        throwFailure();
    }

    /** Refer to DirectConnection::path(). */
    DirectPath path() const {
        const std::scoped_lock lock(mutex_);
        if (!finder_ || !finder_->connected()) return DirectPath::Relayed;
        switch (finder_->kind()) {
            case CandidateKind::Local: return DirectPath::Local;
            case CandidateKind::Public: return DirectPath::Public;
            case CandidateKind::Relay: break;
        }
        return DirectPath::Relayed;
    }

    /**
     * Refer to InputStream::readSome().
     * @param out  The destination.
     */
    std::size_t readSome(std::span<std::uint8_t> out) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return failed() || (transport_ && (transport_->readable() || transport_->ended())); });
        if (stopped_) return 0;
        if (transport_ && transport_->readable()) {
            const std::size_t size = transport_->read(out);
            flush(Clock::now());  // The other computer can wait for the space.
            return size;
        }
        if (transport_ && transport_->ended()) return 0;
        throwFailure();
        return 0;
    }

    /**
     * Refer to OutputStream::write().
     * @param data  The data.
     */
    void write(std::span<const std::uint8_t> data) {
        std::unique_lock lock(mutex_);
        if (!transport_) throw NetworkError("There is no connection.");
        while (!data.empty()) {
            throwFailure();
            const std::size_t size = transport_->write(data);
            data = data.subspan(size);
            if (size > 0) flush(Clock::now());
            else changed_.wait(lock);
        }
    }

    /** Refer to Stream::shutdown(). */
    void shutdown() noexcept {
        const std::scoped_lock lock(mutex_);
        if (stopped_) return;
        stopped_ = true;
        if (transport_) transport_->finish();
        lingerEnd_ = Clock::now() + kLinger;
        changed_.notify_all();
        wake();
    }

private:
    /** Tell if the connection cannot continue. */
    bool failed() const { return stopped_ || !problem_.empty(); }

    /** Throw the error if the connection cannot continue. */
    void throwFailure() const {
        if (stopped_) throw NetworkError("The connection is closed.");
        if (!problem_.empty()) throw NetworkError(problem_);
    }

    /** Make the thread look at the new state. */
    void wake() {
        if (sockets_) sockets_->wake();
    }

    /** The function of the thread. */
    void run() {
        try {
            prepare();
            operate();
        } catch (const std::exception& error) {
            const std::scoped_lock lock(mutex_);
            problem_ = error.what();
            changed_.notify_all();
        }
    }

    /** Open the sockets, and find the servers. */
    void prepare() {
        auto sockets = std::make_unique<DatagramSockets>();
        PathSettings settings;
        settings.local = sockets->localAddresses();
        settings.relayOnly = options_.relayOnly;
        for (const Endpoint& server : options_.stunServers) {
            const std::vector<Address> addresses = findAddresses(server);
            settings.stun.insert(settings.stun.end(), addresses.begin(), addresses.end());
        }
        std::vector<std::unique_ptr<TurnTunnel>> tunnels;
        for (const TurnServer& server : options_.turnServers) {
            if (server.transport != TurnTransport::Udp) {
                if (tunnels.size() == kMaxTunnels) continue;
                tunnels.push_back(std::make_unique<TurnTunnel>(server.address, server.transport == TurnTransport::Tls,
                                                               [&wakes = *sockets] { wakes.wake(); }));
                Address address;
                address.tunnel = static_cast<std::uint8_t>(tunnels.size());
                settings.relays.push_back({address, server.userName, server.password});
                continue;
            }
            for (const Address& address : findAddresses(server.address)) {
                settings.relays.push_back({address, server.userName, server.password});
            }
        }
        const std::scoped_lock lock(mutex_);
        sockets_ = std::move(sockets);
        tunnels_ = std::move(tunnels);
        finder_.emplace(std::move(settings), Clock::now());
    }

    /** Receive and send until the end. */
    void operate() {
        std::unique_lock lock(mutex_);
        for (;;) {
            Time now = Clock::now();
            flush(now);
            if (!gathered_ && finder_->gathered(now)) gathered_ = true;
            changed_.notify_all();
            if (isDone(now)) break;
            sleepEnd_ = std::min(nextTime(), now + kLongestWait);
            // Without ceil(), the thread would wake up a little before the time.
            const auto wait = std::chrono::ceil<milliseconds>(sleepEnd_ - Clock::now());
            lock.unlock();
            auto packet = sockets_->receive(std::max(milliseconds(0), wait));
            lock.lock();
            sleepEnd_ = Time{};
            now = Clock::now();
            for (int i = 0; packet && i < kBatch; ++i) {
                use(packet->first, packet->second, now);
                packet = sockets_->receive(milliseconds(0));
            }
            Address server;
            for (const auto& tunnel : tunnels_) {
                ++server.tunnel;
                while (const auto data = tunnel->receive()) use(server, *data, now);
            }
        }
        finder_->close(out_);
        sendAll();
    }

    /**
     * Use a packet from the network.
     * @param from    The sender.
     * @param packet  The packet.
     * @param now     The time.
     */
    void use(const Address& from, ByteView packet, Time now) {
        const auto data = finder_->receive(from, packet, now);
        if (data && transport_) transport_->receive(*data, now);
    }

    /** Get the time for the next work without a packet. */
    Time nextTime() const {
        Time time = finder_->nextTime();
        if (transport_ && finder_->connected()) time = std::min(time, transport_->nextTime());
        if (transport_ && !finder_->connected()) time = std::min(time, connectEnd_);
        return stopped_ ? std::min(time, lingerEnd_) : time;
    }

    /**
     * Tell if the thread can end, and examine the state of the connection.
     * @param now  The time.
     */
    bool isDone(Time now) {
        const bool connected = transport_ && finder_->connected();
        if (stopped_) return !connected || transport_->delivered() || now >= lingerEnd_;
        if (transport_ && !connected && now >= connectEnd_) {
            problem_ = "There is no path to the other computer.";
            if (const std::string more = finder_->problems(); !more.empty()) problem_ += " " + more;
        } else if (connected && now - std::max(transport_->lastReceived(), finder_->lastHeard()) > kSilence) {
            problem_ = "The other computer does not answer.";
        } else {
            return false;
        }
        changed_.notify_all();
        return true;
    }

    /**
     * Send all packets that are ready.
     * @param now  The time.
     */
    void flush(Time now) {
        finder_->next(out_, now);
        sendAll();
        if (!transport_ || !finder_->connected()) return;
        while (transport_->nextPacket(packet_, now)) out_.push_back(finder_->wrap(packet_));
        sendAll();
        // The thread must not sleep too long after a call from a different one.
        if (sleepEnd_ != Time{} && nextTime() < sleepEnd_) {
            sleepEnd_ = Time{};
            wake();
        }
    }

    /** Give the packets to the sockets. */
    void sendAll() {
        for (const Datagram& item : out_) {
            if (item.to.tunnel != 0) tunnels_[item.to.tunnel - 1U]->send(item.data);
            else sockets_->send(item.to, item.data);
        }
        out_.clear();
    }

    const DirectRole role_;
    const DirectOptions options_;

    mutable std::mutex mutex_;  ///< Protects all members below. The thread does not hold it while it waits.
    std::condition_variable changed_;
    std::unique_ptr<DatagramSockets> sockets_;
    std::vector<std::unique_ptr<TurnTunnel>> tunnels_;  ///< They use the sockets to wake the thread.
    std::optional<PathFinder> finder_;
    std::optional<Transport> transport_;
    std::optional<Offer> own_;
    bool gathered_ = false;
    bool stopped_ = false;
    std::string problem_;
    Time connectEnd_{}, lingerEnd_{};
    Time sleepEnd_{};  ///< The thread waits until this time, or 0 if it does not wait.
    std::deque<Datagram> out_;
    std::vector<std::uint8_t> packet_;
    std::thread thread_;  ///< The last member, because the thread uses the others.
};

DirectConnection::DirectConnection(DirectRole role, DirectOptions options)
    : worker_(std::make_unique<Worker>(role, std::move(options))) {}

DirectConnection::~DirectConnection() = default;

std::string DirectConnection::offer() { return worker_->offer(); }

void DirectConnection::connect(std::string_view offer) { worker_->connect(offer); }

DirectPath DirectConnection::path() const { return worker_->path(); }

std::size_t DirectConnection::readSome(std::span<std::uint8_t> out) { return worker_->readSome(out); }

void DirectConnection::write(std::span<const std::uint8_t> data) { worker_->write(data); }

void DirectConnection::shutdown() noexcept { worker_->shutdown(); }

}  // namespace solidvnc::p2p
