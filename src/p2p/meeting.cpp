// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/p2p/meeting.h"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <deque>
#include <list>
#include <mutex>
#include <stdexcept>
#include <thread>

#include "meeting_link.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"

namespace solidvnc::p2p {
namespace {

using std::chrono::milliseconds;
using std::chrono::seconds;

constexpr std::size_t kOneTimeSize = 9, kPermanentSize = 16;
constexpr std::size_t kMaxVisitors = 8;  ///< The clients that can connect at the same time.
constexpr milliseconds kFirstRetry = seconds(1), kLastRetry = seconds(60);

/**
 * Get the code in a CODE message.
 * @param word  The word.
 */
std::string readCode(const std::string& word) {
    if (word == kNoWord) return {};
    try {
        return parseMeetingCode(word);
    } catch (const std::invalid_argument&) {
        throw ProtocolError("The meeting service sent an incorrect code.");
    }
}

}  // namespace

std::string parseMeetingCode(std::string_view text) {
    std::string code;
    for (char letter : text) {
        if (letter == ' ' || letter == '-') continue;
        if (letter >= 'A' && letter <= 'Z') letter = static_cast<char>(letter - 'A' + 'a');
        code += letter;
    }
    const auto all = [&](auto test) { return std::ranges::all_of(code, test); };
    const bool oneTime = code.size() == kOneTimeSize && all([](char c) { return c >= '0' && c <= '9'; });
    const bool permanent = code.size() == kPermanentSize &&
                           all([](char c) { return (c >= 'a' && c <= 'z') || (c >= '2' && c <= '7'); });
    if (!oneTime && !permanent) throw std::invalid_argument("The code is not correct.");
    return code;
}

std::string formatMeetingCode(std::string_view code) {
    const std::size_t group = code.size() == kOneTimeSize ? 3 : 4;
    std::string result;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (i > 0 && i % group == 0) result += '-';
        result += code[i];
    }
    return result;
}

std::string createMeetingSecret() {
    std::array<std::uint8_t, 32> secret;
    tls::randomBytes(secret);
    return toBase64Url(secret);
}

/** Keeps the connection to the service, and connects to the clients. */
class MeetingHost::Worker {
public:
    /**
     * Start the thread.
     * @param options    The settings.
     * @param secret     The secret of this computer, or empty.
     * @param onChanged  The listener, or empty.
     */
    Worker(MeetingOptions options, std::string secret, std::function<void(const MeetingState&)> onChanged)
        : options_(std::move(options)), secret_(std::move(secret)), onChanged_(std::move(onChanged)),
          thread_([this] { run(); }) {}

    ~Worker() {
        stop();
        thread_.join();
        for (Visit& visit : visits_) visit.thread.join();
    }

    /**
     * Refer to MeetingHost::useOneTimeCode().
     * @param on  True for a new code.
     */
    void useOneTimeCode(bool on) {
        std::shared_ptr<MeetingLink> link;
        {
            const std::scoped_lock lock(mutex_);
            oneTime_ = on;
            if (state_.connected) link = link_;
        }
        if (link) trySend(*link, {"CODE", on ? "NEW" : std::string(kNoWord)});
    }

    /** Refer to MeetingHost::accept(). */
    MeetingVisitor accept() {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return stopped_ || !ready_.empty(); });
        if (stopped_) return {};
        MeetingVisitor visitor = std::move(ready_.front());
        ready_.pop_front();
        return visitor;
    }

    /** Refer to MeetingHost::stop(). */
    void stop() noexcept {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
        if (link_) link_->shutdown();
        for (Visit& visit : visits_) {
            if (visit.connection) visit.connection->shutdown();
        }
        changed_.notify_all();
    }

private:
    /** A client that connects now. */
    struct Visit {
        std::unique_ptr<DirectConnection> connection;
        bool byOneTimeCode = false;
        bool ended = false;  ///< The thread does nothing more.
        std::thread thread;
    };

    /** The function of the thread. */
    void run() {
        milliseconds retry = kFirstRetry;
        for (;;) {
            std::shared_ptr<MeetingLink> link;
            {
                const std::scoped_lock lock(mutex_);
                if (stopped_) return;
                link = link_ = std::make_shared<MeetingLink>(options_);
            }
            MeetingState state;
            try {
                link->open();
                start(*link);
                retry = kFirstRetry;
                for (;;) handle(link, link->receive());
            } catch (const std::exception& error) {
                state.problem = error.what();
            }
            link->shutdown();
            std::unique_lock lock(mutex_);
            if (stopped_) return;
            change(lock, std::move(state));
            changed_.wait_for(lock, retry, [&] { return stopped_; });
            retry = std::min(retry * 2, kLastRetry);
        }
    }

    /**
     * Register this computer at the service.
     * @param link  The connection.
     */
    void start(MeetingLink& link) {
        MeetingState state;
        if (!secret_.empty()) {
            link.send({"WAIT", secret_});
            const MeetingMessage answer = link.receive(options_.timeout);
            if (answer.size() != 2 || answer[0] != "WAITING") throwIncorrect();
            state.permanentCode = readCode(answer[1]);
        }
        state.connected = true;
        bool oneTime = false;
        {
            std::unique_lock lock(mutex_);
            oneTime = oneTime_;
            change(lock, std::move(state));
        }
        if (oneTime) link.send({"CODE", "NEW"});
    }

    /**
     * Do the work for a message.
     * @param link     The connection.
     * @param message  The message.
     */
    void handle(const std::shared_ptr<MeetingLink>& link, const MeetingMessage& message) {
        if (message[0] == "CODE" && message.size() == 2) {
            std::unique_lock lock(mutex_);
            MeetingState state = state_;
            state.oneTimeCode = readCode(message[1]);
            // The service removes a code after its first client. Do not ask for a new one after a failure.
            oneTime_ = !state.oneTimeCode.empty();
            change(lock, std::move(state));
        } else if (message[0] == "CALL" && message.size() == 4) {
            meet(link, message);
        } else {
            throwIncorrect();
        }
    }

    /**
     * Connect to a client in a thread of its own.
     * @param link     The connection to the service.
     * @param message  The CALL message: the number of the call, the kind of the code, and the offer.
     */
    void meet(const std::shared_ptr<MeetingLink>& link, const MeetingMessage& message) {
        removeEnded();
        const std::scoped_lock lock(mutex_);
        if (stopped_) return;
        if (visits_.size() + ready_.size() >= kMaxVisitors) {
            trySend(*link, {"REFUSE", message[1]});
            return;
        }
        Visit& visit = visits_.emplace_back();
        visit.connection = std::make_unique<DirectConnection>(DirectRole::Server, link->direct());
        visit.byOneTimeCode = message[2] == "ONCE";
        visit.thread = std::thread([this, link, &visit, number = message[1], offer = message[3]] {
            bool connected = false;
            bool answered = false;
            try {
                const std::string own = visit.connection->offer();
                link->send({"ANSWER", number, own});
                answered = true;
                visit.connection->connect(offer);
                connected = true;
            } catch (const std::exception&) {
                // The client shows the problem to its user.
                if (!answered) trySend(*link, {"REFUSE", number});
            }
            const std::scoped_lock guard(mutex_);
            if (connected && !stopped_) ready_.push_back({std::move(visit.connection), visit.byOneTimeCode});
            visit.ended = true;
            changed_.notify_all();
        });
    }

    /** Remove the visits that ended. */
    void removeEnded() {
        std::list<Visit> ended;
        {
            const std::scoped_lock lock(mutex_);
            for (auto it = visits_.begin(); it != visits_.end();) {
                const auto next = std::next(it);
                if (it->ended) ended.splice(ended.end(), visits_, it);
                it = next;
            }
        }
        for (Visit& visit : ended) visit.thread.join();
    }

    /**
     * Send a message. A failure also ends receive(), thus this function does not report it.
     * @param link     The connection.
     * @param message  The message.
     */
    static void trySend(MeetingLink& link, const MeetingMessage& message) noexcept {
        try {
            link.send(message);
        } catch (const std::exception&) {
            link.shutdown();
        }
    }

    /**
     * Set the state, and tell the listener.
     * @param lock   The lock. The function opens it while the listener runs.
     * @param state  The new state.
     */
    void change(std::unique_lock<std::mutex>& lock, MeetingState state) {
        if (state == state_) return;
        state_ = state;
        lock.unlock();
        if (onChanged_) onChanged_(state);
        lock.lock();
    }

    /** Stop because of an incorrect message. */
    [[noreturn]] static void throwIncorrect() {
        throw ProtocolError("The meeting service sent an incorrect message.");
    }

    const MeetingOptions options_;
    const std::string secret_;
    const std::function<void(const MeetingState&)> onChanged_;

    std::mutex mutex_;  ///< Protects the members below.
    std::condition_variable changed_;
    std::shared_ptr<MeetingLink> link_;
    MeetingState state_;
    std::list<Visit> visits_;
    std::deque<MeetingVisitor> ready_;
    bool oneTime_ = false;
    bool stopped_ = false;
    std::thread thread_;  ///< The last member, because the thread uses the others.
};

MeetingHost::MeetingHost(MeetingOptions options, std::string secret, std::function<void(const MeetingState&)> onChanged)
    : worker_(std::make_unique<Worker>(std::move(options), std::move(secret), std::move(onChanged))) {}

MeetingHost::~MeetingHost() = default;

void MeetingHost::useOneTimeCode(bool on) { worker_->useOneTimeCode(on); }

MeetingVisitor MeetingHost::accept() { return worker_->accept(); }

void MeetingHost::stop() noexcept { worker_->stop(); }

/** Makes one connection. */
class MeetingClient::Worker {
public:
    /**
     * Prepare a connection.
     * @param options  The settings.
     */
    explicit Worker(MeetingOptions options) : options_(std::move(options)), link_(options_) {}

    /**
     * Refer to MeetingClient::connect().
     * @param text  The code, as the user wrote it.
     */
    std::unique_ptr<DirectConnection> connect(std::string_view text) {
        const std::string code = parseMeetingCode(text);
        try {
            link_.open();
            {
                const std::scoped_lock lock(mutex_);
                checkStop();
                connection_ = std::make_unique<DirectConnection>(DirectRole::Client, link_.direct());
            }
            link_.send({"CALL", code, connection_->offer()});
            const MeetingMessage answer = link_.receive(options_.timeout);
            if (answer.size() != 2 || answer[0] != "ANSWER") {
                throw ProtocolError("The meeting service sent an incorrect message.");
            }
            connection_->connect(answer[1]);
        } catch (const Error&) {
            const std::scoped_lock lock(mutex_);
            checkStop();
            throw;
        }
        link_.shutdown();
        const std::scoped_lock lock(mutex_);
        checkStop();
        return std::move(connection_);
    }

    /** Refer to MeetingClient::shutdown(). */
    void shutdown() noexcept {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
        link_.shutdown();
        if (connection_) connection_->shutdown();
    }

private:
    /** Throw an error after shutdown(). */
    void checkStop() const {
        if (stopped_) throw CancelledError("The user stopped the connection.");
    }

    const MeetingOptions options_;
    MeetingLink link_;
    std::mutex mutex_;  ///< Protects the members below.
    std::unique_ptr<DirectConnection> connection_;
    bool stopped_ = false;
};

MeetingClient::MeetingClient(MeetingOptions options) : worker_(std::make_unique<Worker>(std::move(options))) {}

MeetingClient::~MeetingClient() = default;

std::unique_ptr<DirectConnection> MeetingClient::connect(std::string_view code) { return worker_->connect(code); }

void MeetingClient::shutdown() noexcept { worker_->shutdown(); }

}  // namespace solidvnc::p2p
