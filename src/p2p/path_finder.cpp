// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "path_finder.h"

#include <algorithm>

namespace solidvnc::p2p {
namespace {

using std::chrono::milliseconds;
using std::chrono::seconds;

constexpr auto kFirstWait = milliseconds(250);    ///< The time before a request starts again. It doubles each time.
constexpr int kServerTries = 5;
constexpr int kCheckTries = 4;
constexpr auto kGatherTime = seconds(3);          ///< The longest time to wait for the servers.
constexpr auto kCheckDelay = milliseconds(10);    ///< The time between the first requests on two paths.
constexpr auto kRelayDelay = milliseconds(500);
constexpr auto kKeepTime = seconds(15);           ///< A router closes its port after 30 seconds or more.
constexpr int kMaxFailures = 6;
constexpr std::size_t kMaxPaths = 100;

constexpr std::uint16_t kFirstChannel = 0x4000;
constexpr std::size_t kMaxChannels = 0x1000;
constexpr std::size_t kChannelHeader = 4;
constexpr auto kPermissionTime = seconds(240);    ///< The server forgets a permission after 300 seconds.
constexpr std::uint32_t kUdp = 17U << 24;
constexpr int kWrongPassword = 401, kOldNonce = 438;

/**
 * Tell if only the near network can use an address.
 * @param address  The address.
 */
bool isPrivate(const Address& address) {
    const auto& ip = address.ip;
    if (address.isV6) return (ip[0] & 0xFE) == 0xFC || (ip[0] == 0xFE && (ip[1] & 0xC0) == 0x80) || ip[0] == 0;
    return ip[0] == 10 || ip[0] == 127 || (ip[0] == 172 && (ip[1] & 0xF0) == 16) || (ip[0] == 192 && ip[1] == 168) ||
           (ip[0] == 169 && ip[1] == 254) || (ip[0] == 100 && (ip[1] & 0xC0) == 64);
}

/**
 * Add a candidate if it is not in the list.
 * @param list  The list.
 * @param item  The candidate.
 */
void addCandidate(std::vector<Candidate>& list, const Candidate& item) {
    const bool known = std::ranges::find(list, item.address, &Candidate::address) != list.end();
    if (!known && list.size() < Offer::kMaxCandidates) list.push_back(item);
}

}  // namespace

void RequestQueue::add(const TransactionId& id, Datagram datagram, int tries, Done done) {
    items_.push_back({id, std::move(datagram), tries, kFirstWait, Time{}, std::move(done)});
}

bool RequestQueue::answer(const StunMessage& answer, Time now) {
    const auto item = std::ranges::find(items_, answer.id, &Item::id);
    if (item == items_.end()) return false;
    // The function can add the next request.
    const Done done = std::move(item->done);
    items_.erase(item);
    done(&answer, now);
    return true;
}

void RequestQueue::hurry(const TransactionId& id) {
    const auto item = std::ranges::find(items_, id, &Item::id);
    if (item != items_.end() && item->tries > 0) item->time = Time{};
}

void RequestQueue::next(std::deque<Datagram>& out, Time now) {
    std::vector<Done> ended;
    for (auto item = items_.begin(); item != items_.end();) {
        if (item->time > now) {
            ++item;
        } else if (item->tries-- > 0) {
            out.push_back(item->datagram);
            item->time = now + item->wait;
            item->wait *= 2;
            ++item;
        } else {
            ended.push_back(std::move(item->done));
            item = items_.erase(item);
        }
    }
    for (const Done& done : ended) done(nullptr, now);
}

Time RequestQueue::nextTime() const {
    Time time = Time::max();
    for (const Item& item : items_) time = std::min(time, item.time);
    return time;
}

Relay::Relay(RelayServer server, RequestQueue& requests) : server_(std::move(server)), requests_(requests) { allocate(); }

void Relay::request(StunMethod method, std::function<void(StunMessage&)> fill, RequestQueue::Done done, bool again) {
    StunMessage message(method, StunClass::Request, StunMessage::randomId());
    fill(message);
    if (!key_.empty()) {
        message.add(StunAttribute::UserName, server_.user).add(StunAttribute::Realm, realm_).add(StunAttribute::Nonce, nonce_);
    }
    const bool hadKey = !key_.empty();
    requests_.add(message.id, {server_.address, message.encode(key_)}, kServerTries,
                  [=, this](const StunMessage* answer, Time now) {
        const int code = answer != nullptr ? answer->errorCode() : 0;
        // The first answer has the values for the password. Later, the server can want a new number.
        if ((code == kWrongPassword && !hadKey) || (code == kOldNonce && !again)) {
            realm_ = answer->text(StunAttribute::Realm);
            nonce_ = answer->text(StunAttribute::Nonce);
            key_ = turnKey(server_.user, realm_, server_.password);
            return request(method, fill, done, code == kOldNonce);
        }
        // A stranger can send an answer too, but does not have the key.
        if (answer != nullptr && code == 0 && hadKey && !answer->verify(key_)) answer = nullptr;
        done(answer, now);
    });
}

void Relay::allocate() {
    request(StunMethod::Allocate, [this](StunMessage& message) {
        message.addNumber(StunAttribute::Transport, kUdp);
        if (server_.address.isV6) message.addNumber(StunAttribute::AddressFamily, 2U << 24);
    }, [this](const StunMessage* answer, Time now) {
        ready_ = true;
        if (answer == nullptr) {
            error_ = "The relay server did not answer.";
        } else if (answer->kind == StunClass::Success) {
            address_ = answer->address(StunAttribute::RelayedAddress);
            mapped_ = answer->address(StunAttribute::XorMappedAddress);
            renewTime_ = now + kPermissionTime;
        } else if (answer->errorCode() == kWrongPassword) {
            error_ = "The relay server did not accept the user name or the password.";
        } else {
            error_ = "The relay server refused the connection (error " + std::to_string(answer->errorCode()) + ").";
        }
    });
}

void Relay::permit(const Address& peer) {
    if (std::ranges::find(channels_, peer) != channels_.end() || channels_.size() >= kMaxChannels) return;
    channels_.push_back(peer);
    bind(channels_.size() - 1);
}

void Relay::bind(std::size_t channel) {
    request(StunMethod::ChannelBind, [this, channel](StunMessage& message) {
        message.addNumber(StunAttribute::ChannelNumber, static_cast<std::uint32_t>(kFirstChannel + channel) << 16);
        message.addAddress(StunAttribute::PeerAddress, channels_[channel]);
    }, [](const StunMessage*, Time) {});
}

Datagram Relay::wrap(const Address& peer, ByteView data) const {
    const auto channel = static_cast<std::size_t>(std::ranges::find(channels_, peer) - channels_.begin()) + kFirstChannel;
    Datagram result{server_.address, {}};
    result.data.reserve(kChannelHeader + data.size());
    for (const std::size_t value : {channel, data.size()}) {
        result.data.push_back(static_cast<std::uint8_t>(value >> 8));
        result.data.push_back(static_cast<std::uint8_t>(value));
    }
    result.data.insert(result.data.end(), data.begin(), data.end());
    return result;
}

std::optional<Bytes> Relay::unwrap(ByteView packet, Address& peer) const {
    if (isStun(packet)) {
        // The data of a computer that uses a different port than the permitted one.
        const auto message = StunMessage::parse(packet);
        if (!message || message->method != StunMethod::Data || message->kind != StunClass::Indication) return std::nullopt;
        const auto from = message->address(StunAttribute::PeerAddress);
        const auto data = message->find(StunAttribute::Data);
        if (!from || !data) return std::nullopt;
        peer = *from;
        return Bytes(data->begin(), data->end());
    }
    if (packet.size() < kChannelHeader) return std::nullopt;
    const std::size_t channel = static_cast<std::size_t>(packet[0] << 8 | packet[1]);
    const std::size_t size = static_cast<std::size_t>(packet[2] << 8 | packet[3]);
    if (channel < kFirstChannel || channel - kFirstChannel >= channels_.size() || size > packet.size() - kChannelHeader) {
        return std::nullopt;
    }
    peer = channels_[channel - kFirstChannel];
    const ByteView data = packet.subspan(kChannelHeader, size);
    return Bytes(data.begin(), data.end());
}

void Relay::renew(Time now) {
    if (now < renewTime_) return;
    renewTime_ = now + kPermissionTime;
    request(StunMethod::Refresh, [](StunMessage&) {}, [](const StunMessage*, Time) {});
    for (std::size_t i = 0; i < channels_.size(); ++i) bind(i);
}

Datagram Relay::close() const {
    StunMessage message(StunMethod::Refresh, StunClass::Request, StunMessage::randomId());
    message.addNumber(StunAttribute::Lifetime, 0);
    message.add(StunAttribute::UserName, server_.user).add(StunAttribute::Realm, realm_).add(StunAttribute::Nonce, nonce_);
    return {server_.address, message.encode(key_)};
}

PathFinder::PathFinder(PathSettings settings, Time now)
    : settings_(std::move(settings)), startTime_(now), own_(Offer::create()) {
    askPublicAddress();
    for (const RelayServer& server : settings_.relays) {
        if (canReach(server.address)) relays_.push_back(std::make_unique<Relay>(server, requests_));
    }
}

void PathFinder::askPublicAddress() {
    for (const Address& server : settings_.stun) {
        if (!canReach(server) || settings_.relayOnly) continue;
        ++waiting_;
        const StunMessage message(StunMethod::Binding, StunClass::Request, StunMessage::randomId());
        requests_.add(message.id, {server, message.encode()}, kServerTries, [this](const StunMessage* answer, Time) {
            --waiting_;
            if (answer == nullptr || answer->kind != StunClass::Success) return;
            auto address = answer->address(StunAttribute::XorMappedAddress);
            if (!address) address = answer->address(StunAttribute::MappedAddress);
            if (address) public_.push_back(*address);  // After offer(), the value has no effect.
        });
    }
}

bool PathFinder::canReach(const Address& address) const {
    return address.tunnel != 0 || std::ranges::any_of(settings_.local, [&](const Address& local) { return local.isV6 == address.isV6; });
}

bool PathFinder::gathered(Time now) const {
    if (now >= startTime_ + kGatherTime) return true;
    bool direct = true, tunnels = true, hasAddress = false;
    for (const auto& relay : relays_) {
        const bool tunnel = relay->server().tunnel != 0;
        (tunnel ? tunnels : direct) &= relay->ready();
        hasAddress |= !tunnel && relay->address();
    }
    // If UDP operates, the slower connections with TCP are not necessary.
    return waiting_ == 0 && direct && (tunnels || hasAddress);
}

const Offer& PathFinder::offer() {
    if (std::exchange(complete_, true)) return own_;
    if (!settings_.relayOnly) {
        for (const Address& address : settings_.local) addCandidate(own_.candidates, {CandidateKind::Local, address});
        for (const Address& address : public_) addCandidate(own_.candidates, {CandidateKind::Public, address});
    }
    for (const auto& relay : relays_) {
        // The address of a TCP connection is not good for UDP.
        const bool useful = relay->mapped() && relay->server().tunnel == 0;
        if (useful && !settings_.relayOnly) addCandidate(own_.candidates, {CandidateKind::Public, *relay->mapped()});
        if (relay->address()) addCandidate(own_.candidates, {CandidateKind::Relay, *relay->address()});
    }
    keepTime_ = Time{};
    return own_;
}

std::string PathFinder::problems() const {
    std::string text;
    for (const auto& relay : relays_) {
        if (!relay->error().empty() && text.find(relay->error()) == std::string::npos) text += (text.empty() ? "" : " ") + relay->error();
    }
    return text;
}

void PathFinder::start(Offer other, bool selects, Time now) {
    other_ = std::move(other);
    keepTime_ = Time::max();
    selects_ = selects;
    // A direct path often needs the second request, because the first one only opens the router.
    Time direct = now, relayed = settings_.relayOnly ? now : now + kRelayDelay;
    const auto add = [&](Relay* relay, const Candidate& item) {
        Time& time = relay != nullptr || item.kind == CandidateKind::Relay ? relayed : direct;
        if (addPath(relay, item.address, item.kind, time) != nullptr) time += kCheckDelay;
    };
    if (!settings_.relayOnly) {
        for (const Candidate& item : other_->candidates) {
            if (canReach(item.address)) add(nullptr, item);
        }
    }
    for (const auto& relay : relays_) {
        for (const Candidate& item : other_->candidates) {
            const bool useful = item.kind != CandidateKind::Local || !isPrivate(item.address);
            if (useful && relay->address() && relay->address()->isV6 == item.address.isV6) add(relay.get(), item);
        }
    }
}

PathFinder::Path* PathFinder::addPath(Relay* relay, const Address& remote, CandidateKind kind, Time now) {
    for (Path& path : paths_) {
        if (path.relay == relay && path.remote == remote) return &path;
    }
    if (paths_.size() >= kMaxPaths) return nullptr;
    if (relay != nullptr) relay->permit(remote);
    Path path;
    path.relay = relay;
    path.remote = remote;
    path.start = now;
    path.kind = relay != nullptr ? CandidateKind::Relay : kind;
    const bool twoRelays = relay != nullptr && kind == CandidateKind::Relay;
    const bool tunnel = relay != nullptr && relay->server().tunnel != 0;
    path.rank = static_cast<int>(path.kind) * 8 + (twoRelays ? 0 : 4) + (tunnel ? 0 : 2) + (remote.isV6 ? 1 : 0);
    return &paths_.emplace_back(path);
}

void PathFinder::check(Path& path, bool select, int tries) {
    path.waits = true;
    StunMessage message(StunMethod::Binding, StunClass::Request, StunMessage::randomId());
    path.request = message.id;
    message.add(StunAttribute::UserName, other_->name + ":" + own_.name);
    message.addNumber(StunAttribute::Priority, static_cast<std::uint32_t>(path.rank) << 24);
    if (select) message.add(StunAttribute::UseCandidate, ByteView());
    requests_.add(message.id, wrap(path, message.encode(viewOf(other_->password))), tries,
                  [this, &path, select](const StunMessage* answer, Time now) {
                      endCheck(path, answer != nullptr && answer->kind == StunClass::Success, select, now);
                  });
}

void PathFinder::endCheck(Path& path, bool answered, bool selected, Time now) {
    path.waits = false;
    path.works = answered;
    if (!answered) {
        // Other paths can operate again after a change of the network.
        if (&path == selected_) {
            for (Path& item : paths_) {
                item.failures = 0;
                item.start = now;
            }
            return;
        }
        ++path.failures;
        path.start = path.failures >= kMaxFailures ? Time::max() : now + seconds(path.failures);
        return;
    }
    path.failures = 0;
    path.start = now + kKeepTime;
    if (!selects_) return;
    if (selected) {
        if (selected_ == nullptr || !selected_->works || path.rank >= selected_->rank) selected_ = &path;
    } else if (&path != selected_ && (selected_ == nullptr || !selected_->works || path.rank > selected_->rank)) {
        check(path, true, kCheckTries);
    }
}

void PathFinder::answerCheck(Relay* relay, const Address& from, ByteView packet, Time now) {
    const auto message = StunMessage::parse(packet);
    if (!message || message->method != StunMethod::Binding) return;
    if (message->kind != StunClass::Request) {
        if (!other_ || !message->verify(viewOf(other_->password))) return;
        lastHeard_ = now;
        requests_.answer(*message, now);
        return;
    }
    if (!message->text(StunAttribute::UserName).starts_with(own_.name + ":") || !message->verify(viewOf(own_.password))) return;
    if (!other_) return;  // The other computer tries again.
    lastHeard_ = now;
    Path* const path = addPath(relay, from, CandidateKind::Public, now);
    if (path == nullptr) return;
    StunMessage answer(StunMethod::Binding, StunClass::Success, message->id);
    answer.addAddress(StunAttribute::XorMappedAddress, from);
    answers_.push_back(wrap(*path, answer.encode(viewOf(own_.password))));
    // The router of the other computer is open now, thus the next request can arrive.
    if (!path->works && path->waits) requests_.hurry(path->request);
    else if (!path->works) path->start = now;
    if (!selects_ && message->find(StunAttribute::UseCandidate)) selected_ = path;
}

std::optional<Bytes> PathFinder::receive(const Address& from, ByteView packet, Time now) {
    Relay* relay = nullptr;
    Address sender = from;
    std::optional<Bytes> inner;
    for (const auto& item : relays_) {
        if (item->server() == from && (inner = item->unwrap(packet, sender))) relay = item.get();
    }
    if (relay != nullptr) {
        packet = *inner;
    } else if (isStun(packet)) {
        // The answer of a server has no key that this class knows.
        const bool isServer = std::ranges::find(settings_.stun, from) != settings_.stun.end() ||
                              std::ranges::any_of(relays_, [&](const auto& item) { return item->server() == from; });
        if (isServer) {
            const auto message = StunMessage::parse(packet);
            if (message && message->kind != StunClass::Request) {
                requests_.answer(*message, now);
                return std::nullopt;
            }
        }
    }
    if (settings_.relayOnly && relay == nullptr) return std::nullopt;
    if (!isStun(packet)) return inner && relay != nullptr ? std::move(inner) : Bytes(packet.begin(), packet.end());
    answerCheck(relay, sender, packet, now);
    return std::nullopt;
}

void PathFinder::next(std::deque<Datagram>& out, Time now) {
    if (now >= keepTime_) {
        keepTime_ = now + kKeepTime;
        askPublicAddress();
    }
    for (const auto& relay : relays_) relay->renew(now);
    for (Path& path : paths_) {
        if (!path.waits && path.start <= now) check(path, selects_ && &path == selected_, kCheckTries);
    }
    requests_.next(out, now);
    out.insert(out.end(), std::make_move_iterator(answers_.begin()), std::make_move_iterator(answers_.end()));
    answers_.clear();
}

Time PathFinder::nextTime() const {
    if (!answers_.empty()) return Time{};
    Time time = std::min(requests_.nextTime(), keepTime_);
    if (!complete_) time = std::min(time, startTime_ + kGatherTime);
    for (const auto& relay : relays_) time = std::min(time, relay->nextTime());
    for (const Path& path : paths_) {
        if (!path.waits) time = std::min(time, path.start);
    }
    return time;
}

Datagram PathFinder::wrap(const Path& path, ByteView data) {
    if (path.relay != nullptr) return path.relay->wrap(path.remote, data);
    return {path.remote, Bytes(data.begin(), data.end())};
}

Datagram PathFinder::wrap(ByteView data) const { return wrap(*selected_, data); }

void PathFinder::close(std::deque<Datagram>& out) const {
    for (const auto& relay : relays_) {
        if (relay->address()) out.push_back(relay->close());
    }
}

}  // namespace solidvnc::p2p
