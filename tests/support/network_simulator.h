// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A simulated network for the transport of direct connections. It uses no real time.
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <random>
#include <utility>
#include <vector>

#include "transport.h"

namespace solidvnc::test {

/** The properties of a network connection. */
struct LinkOptions {
    double rate = 1e6;  ///< In bytes for each second.
    p2p::Duration delay = std::chrono::milliseconds(20);  ///< In one direction.
    std::size_t buffer = 64 * 1024;                       ///< The router drops packets after this amount of data.
    double loss = 0;                                      ///< The part of the packets that is lost without a reason.
    p2p::Duration jitter{};                               ///< The largest additional delay. It changes the sequence.
};

/** One direction of a network connection. Some connections can use it together. */
class Link {
public:
    using Receiver = std::pair<p2p::Transport*, std::vector<std::uint8_t>>;

    /**
     * Make a link.
     * @param options  The properties.
     * @param seed     Selects the lost packets.
     */
    Link(const LinkOptions& options, unsigned seed) : options_(options), random_(seed) {}

    /**
     * Give a packet to the network.
     * @param to      The receiver.
     * @param packet  The packet.
     * @param now     The time.
     */
    void send(p2p::Transport& to, std::vector<std::uint8_t> packet, p2p::Time now) {
        const auto queue = std::max(p2p::Duration{}, free_ - now);
        const double waiting = std::chrono::duration<double>(queue).count() * options_.rate;
        if (waiting + static_cast<double>(packet.size()) > static_cast<double>(options_.buffer)) return;
        const std::chrono::duration<double> time(static_cast<double>(packet.size()) / options_.rate);
        free_ = std::max(free_, now) + std::chrono::duration_cast<p2p::Duration>(time);
        queues_.push_back(std::chrono::duration<double>(free_ - now).count());
        if (std::uniform_real_distribution<>()(random_) < options_.loss) return;
        p2p::Duration extra{};
        if (options_.jitter > p2p::Duration{}) {
            extra = p2p::Duration(std::uniform_int_distribution<p2p::Duration::rep>(0, options_.jitter.count())(random_));
        }
        packets_.emplace(free_ + options_.delay + extra, Receiver{&to, std::move(packet)});
    }

    /** Get the time of the next packet. */
    p2p::Time next() const { return packets_.empty() ? p2p::Time::max() : packets_.begin()->first; }

    /**
     * Give the packets to their receivers.
     * @param now  The time.
     */
    void deliver(p2p::Time now) {
        while (next() <= now) {
            const Receiver item = std::move(packets_.begin()->second);
            packets_.erase(packets_.begin());
            item.first->receive(item.second, now);
        }
    }

    /** Get the delay in the router that 95 % of the packets do not exceed, in seconds. */
    double queueDelay() {
        if (queues_.empty()) return 0;
        const auto position = queues_.begin() + static_cast<std::ptrdiff_t>(queues_.size() * 95 / 100);
        std::ranges::nth_element(queues_, position);
        return *position;
    }

private:
    LinkOptions options_;
    std::mt19937 random_;
    p2p::Time free_{};  ///< The router has sent all packets at this time.
    std::multimap<p2p::Time, Receiver> packets_;
    std::vector<double> queues_;
};

/** Two sides of a connection. */
struct Connection {
    std::unique_ptr<p2p::Transport> client;
    std::unique_ptr<p2p::Transport> server;
};

/**
 * Operate connections until a condition.
 * @param connections  The connections. All of them use the same network.
 * @param up           The direction from the clients.
 * @param down         The direction from the servers.
 * @param now          The time. The function changes it.
 * @param action       Uses the connections. The function calls it after each step, until it returns false.
 */
template <class Action>
void simulate(std::vector<Connection>& connections, Link& up, Link& down, p2p::Time& now, Action action) {
    std::vector<std::uint8_t> packet;
    for (;;) {
        up.deliver(now);
        down.deliver(now);
        if (!action(now)) return;
        p2p::Time next = std::min(up.next(), down.next());
        for (Connection& item : connections) {
            while (item.client->nextPacket(packet, now)) up.send(*item.server, packet, now);
            while (item.server->nextPacket(packet, now)) down.send(*item.client, packet, now);
            next = std::min({next, item.client->nextTime(), item.server->nextTime()});
        }
        next = std::min({next, up.next(), down.next()});
        // A real program has timers with one millisecond.
        now = std::max(now + std::chrono::microseconds(50), std::min(next, now + std::chrono::milliseconds(100)));
    }
}

/**
 * Make the two sides of a connection.
 * @param control  Makes the method for the speed.
 */
template <class Control = p2p::RateControl>
Connection connectSides() {
    constexpr p2p::Token kClient{1, 2, 3}, kServer{4, 5, 6};
    return {std::make_unique<p2p::Transport>(kClient, kServer, std::make_unique<Control>()),
            std::make_unique<p2p::Transport>(kServer, kClient, std::make_unique<Control>())};
}

}  // namespace solidvnc::test
