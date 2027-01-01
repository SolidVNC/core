// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A simulated internet with routers that change addresses, a STUN server and a TURN server.
#pragma once

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include "path_finder.h"

namespace solidvnc::test {

/**
 * Make an IPv4 address.
 * @param a, b, c, d  The numbers.
 * @param port        The port.
 */
inline p2p::Address ipv4(int a, int b, int c, int d, int port) {
    p2p::Address address;
    address.ip = {static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b), static_cast<std::uint8_t>(c),
                  static_cast<std::uint8_t>(d)};
    address.port = static_cast<std::uint16_t>(port);
    return address;
}

/** Tells which computers can send to the public port of a router. */
enum class RouterKind {
    Open,           ///< All computers.
    SameAddress,    ///< The computers that got a packet before.
    SamePort,       ///< The same, but only from the same port.
    Changing,       ///< As SamePort, and each destination gets a different public port.
    Blocked,        ///< The router permits only packets to the TURN server.
    TcpOnly,        ///< The router permits no packets. Only a TCP connection is possible.
};

/** A network that gives each packet to a receiver. */
class Internet {
public:
    using Receiver = std::function<void(const p2p::Address& from, const p2p::Address& to, const p2p::Bytes& data)>;

    /**
     * Connect a computer with a public address.
     * @param ip        The address. Its port is not used.
     * @param receiver  Gets the packets.
     */
    void attach(p2p::Address ip, Receiver receiver) {
        ip.port = 0;
        receivers_[ip] = std::move(receiver);
    }

    /**
     * Send a packet.
     * @param from  The sender.
     * @param to    The receiver.
     * @param data  The data.
     */
    void send(const p2p::Address& from, const p2p::Address& to, const p2p::Bytes& data) { packets_.push_back({from, to, data}); }

    /** Give the packets to their receivers until there are none. */
    void deliver() {
        while (!packets_.empty()) {
            const Packet packet = std::move(packets_.front());
            packets_.pop_front();
            p2p::Address ip = packet.to;
            ip.port = 0;
            if (const auto found = receivers_.find(ip); found != receivers_.end()) found->second(packet.from, packet.to, packet.data);
        }
    }

private:
    struct Packet {
        p2p::Address from, to;
        p2p::Bytes data;
    };

    std::map<p2p::Address, Receiver> receivers_;
    std::deque<Packet> packets_;
};

/** A router with some computers behind it. */
class Router {
public:
    /**
     * Connect the router.
     * @param internet  The network.
     * @param ip        Its public address.
     * @param kind      The kind.
     * @param relay     The only server for RouterKind::Blocked.
     */
    Router(Internet& internet, const p2p::Address& ip, RouterKind kind, const p2p::Address& relay)
        : internet_(internet), ip_(ip), kind_(kind), relay_(relay) {
        internet.attach(ip, [this](const auto& from, const auto& to, const auto& data) { receive(from, to, data); });
    }

    /**
     * Connect a computer.
     * @param address   Its private address and port.
     * @param receiver  Gets the sender and the data of each packet.
     */
    void attach(const p2p::Address& address, std::function<void(const p2p::Address&, const p2p::Bytes&)> receiver) {
        computers_[address] = std::move(receiver);
    }

    /**
     * Send a packet of a computer.
     * @param from  The private address of the computer.
     * @param to    The receiver.
     * @param data  The data.
     */
    void send(const p2p::Address& from, const p2p::Address& to, const p2p::Bytes& data) {
        // The packet can be for a different computer behind this router.
        if (const auto near = computers_.find(to); near != computers_.end()) return near->second(from, data);
        if (kind_ == RouterKind::TcpOnly || (kind_ == RouterKind::Blocked && to != relay_)) return;
        const auto key = std::pair(from, kind_ == RouterKind::Changing ? to : p2p::Address{});
        auto port = ports_.find(key);
        if (port == ports_.end()) {
            port = ports_.emplace(key, ++lastPort_).first;
            owners_[lastPort_] = from;
        }
        permitted_[port->second].insert(to);
        p2p::Address outside = ip_;
        outside.port = port->second;
        internet_.send(outside, to, data);
    }

private:
    void receive(const p2p::Address& from, const p2p::Address& to, const p2p::Bytes& data) {
        const auto owner = owners_.find(to.port);
        if (owner == owners_.end()) return;
        const auto& permitted = permitted_[to.port];
        const bool open = kind_ == RouterKind::Open || permitted.contains(from) ||
                          (kind_ == RouterKind::SameAddress &&
                           std::ranges::any_of(permitted, [&](const auto& item) { return item.ip == from.ip; }));
        if (open) computers_[owner->second](from, data);
    }

    Internet& internet_;
    p2p::Address ip_;
    RouterKind kind_;
    p2p::Address relay_;
    std::uint16_t lastPort_ = 20000;
    std::map<std::pair<p2p::Address, p2p::Address>, std::uint16_t> ports_;
    std::map<std::uint16_t, p2p::Address> owners_;
    std::map<std::uint16_t, std::set<p2p::Address>> permitted_;
    std::map<p2p::Address, std::function<void(const p2p::Address&, const p2p::Bytes&)>> computers_;
};

/** A STUN and TURN server for some clients. */
class StunServer {
public:
    /**
     * Connect the server.
     * @param internet  The network.
     * @param address   Its address and port.
     */
    StunServer(Internet& internet, const p2p::Address& address) : internet_(internet), address_(address) {
        internet.attach(address, [this](const auto& from, const auto& to, const auto& data) {
            if (to.port == address_.port) fromClient(from, data);
            else fromPeer(from, to, data);
        });
    }

    bool refuses = false;      ///< Refuse all users.
    bool oldNonce = false;     ///< Refuse the next request because of its number.
    int relayed = 0;           ///< The packets between clients and other computers.

private:
    struct Client {
        std::uint16_t port = 0;
        std::map<std::uint16_t, p2p::Address> channels;
    };

    void answer(const p2p::Address& to, const p2p::StunMessage& message, const p2p::Bytes& key = {}) {
        internet_.send(address_, to, message.encode(key));
    }

    void fromClient(const p2p::Address& from, const p2p::Bytes& data) {
        using namespace p2p;
        if (data.size() >= 4 && data[0] >= 0x40 && data[0] < 0x80) {
            const auto& client = clients_[from];
            const auto channel = client.channels.find(static_cast<std::uint16_t>(data[0] << 8 | data[1]));
            if (channel == client.channels.end()) return;
            ++relayed;
            Address relay = address_;
            relay.port = client.port;
            internet_.send(relay, channel->second, Bytes(data.begin() + 4, data.end()));
            return;
        }
        const auto message = StunMessage::parse(data);
        if (!message || message->kind != StunClass::Request) return;
        StunMessage reply(message->method, StunClass::Success, message->id);
        if (message->method == StunMethod::Binding) {
            return answer(from, reply.addAddress(StunAttribute::XorMappedAddress, from));
        }
        const Bytes key = turnKey("user", "realm", "secret");
        const bool signedWell = message->verify(key) && !refuses;
        const bool old = signedWell && std::exchange(oldNonce, false);
        if (!signedWell || old) {
            StunMessage error(message->method, StunClass::Error, message->id);
            const Bytes code{0, 0, 4, static_cast<std::uint8_t>(old ? 38 : 1)};
            return answer(from, error.add(StunAttribute::ErrorCode, code).add(StunAttribute::Realm, "realm").add(StunAttribute::Nonce, "nonce"));
        }
        Client& client = clients_[from];
        if (message->method == StunMethod::Allocate) {
            if (client.port == 0) client.port = ++lastPort_;
            Address relay = address_;
            relay.port = client.port;
            reply.addAddress(StunAttribute::RelayedAddress, relay).addAddress(StunAttribute::XorMappedAddress, from);
        } else if (message->method == StunMethod::ChannelBind) {
            client.channels[static_cast<std::uint16_t>(*message->number(StunAttribute::ChannelNumber) >> 16)] =
                *message->address(StunAttribute::PeerAddress);
        }
        answer(from, reply, key);
    }

    void fromPeer(const p2p::Address& from, const p2p::Address& to, const p2p::Bytes& data) {
        using namespace p2p;
        for (auto& [address, client] : clients_) {
            if (client.port != to.port) continue;
            bool permitted = false;
            for (const auto& [number, peer] : client.channels) {
                permitted |= peer.ip == from.ip;
                if (peer != from) continue;
                Bytes packet{static_cast<std::uint8_t>(number >> 8), static_cast<std::uint8_t>(number),
                             static_cast<std::uint8_t>(data.size() >> 8), static_cast<std::uint8_t>(data.size())};
                packet.insert(packet.end(), data.begin(), data.end());
                ++relayed;
                return internet_.send(address_, address, packet);
            }
            if (!permitted) return;
            StunMessage message(StunMethod::Data, StunClass::Indication, StunMessage::randomId());
            message.addAddress(StunAttribute::PeerAddress, from).add(StunAttribute::Data, data);
            return internet_.send(address_, address, message.encode());
        }
    }

    Internet& internet_;
    p2p::Address address_;
    std::uint16_t lastPort_ = 50000;
    std::map<p2p::Address, Client> clients_;
};

}  // namespace solidvnc::test
