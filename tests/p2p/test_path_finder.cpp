// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "router_simulator.h"

using namespace solidvnc;
using namespace solidvnc::p2p;
using namespace solidvnc::test;
using namespace std::chrono_literals;

namespace {

/** Two computers, their routers and a server. */
class World {
public:
    /**
     * Connect all parts.
     * @param client  The router of the client.
     * @param server  The router of the server. Without it, the two computers have one router.
     * @param change  Changes the settings of the two computers.
     */
    World(RouterKind client, std::optional<RouterKind> server, const std::function<void(PathSettings&)>& change = [](PathSettings&) {})
        : stun(internet_, kServer), clientRouter_(internet_, ipv4(203, 0, 113, 1, 0), client, kServer) {
        if (server) serverRouter_.emplace(internet_, ipv4(203, 0, 113, 2, 0), *server, kServer);
        PathSettings settings;
        settings.stun = {kServer};
        settings.relays = {{kServer, "user", "secret"}};
        change(settings);
        sides_[0].emplace(Side{clientRouter_, kClientAddress, makeFinder(settings, kClientAddress)});
        sides_[1].emplace(Side{serverRouter_ ? *serverRouter_ : clientRouter_, kServerAddress, makeFinder(settings, kServerAddress)});
        for (std::size_t i = 0; i < 2; ++i) {
            // The router of a TCP connection is not important for the packets in it.
            internet_.attach(tunnelAddress(i), [this, i](const Address&, const Address&, const Bytes& data) {
                receive(*sides_[i], kTunnel, data);
            });
        }
        for (auto& side : sides_) {
            side->router.attach(side->address, [this, &side](const Address& from, const Bytes& data) {
                receive(*side, from, data);
            });
        }
    }

    /**
     * Let the time pass.
     * @param time  The time.
     */
    void run(Duration time) {
        const Time end = now + time;
        for (; now < end; now += 5ms) {
            for (auto& side : sides_) {
                std::deque<Datagram> out;
                side->finder->next(out, now);
                send(*side, out);
            }
            internet_.deliver();
        }
    }

    /** Exchange the offers, and wait for a path. */
    void connect() {
        run(100ms);
        REQUIRE(client().gathered(now));
        REQUIRE(server().gathered(now));
        const Offer offers[] = {Offer::parse(client().offer().toText()), Offer::parse(server().offer().toText())};
        server().start(offers[0], false, now);
        run(700ms);  // The client gets the offer of the server later.
        client().start(offers[1], true, now);
        run(5s);
    }

    /** Send data in the two directions, and examine it. */
    bool exchange() {
        bool correct = client().connected() && server().connected();
        for (std::size_t i = 0; i < 2 && correct; ++i) {
            const Bytes data{0x80, static_cast<std::uint8_t>(i), 7};
            std::deque<Datagram> out{sides_[i]->finder->wrap(data)};
            auto& received = sides_[1 - i]->received;
            received.clear();
            send(*sides_[i], out);
            internet_.deliver();
            correct = received == std::vector<Bytes>{data};
        }
        return correct;
    }

    PathFinder& client() { return *sides_[0]->finder; }
    PathFinder& server() { return *sides_[1]->finder; }

    /** Get the public address of the TCP connection of a computer. */
    static Address tunnelAddress(std::size_t side) { return ipv4(203, 0, 113, 10 + static_cast<int>(side), 443); }

    /** The address of the TURN server at the end of a TCP connection. */
    static inline const Address kTunnel = [] {
        Address address;
        address.tunnel = 1;
        return address;
    }();

    Time now{1h};
    int tunneled = 0;  ///< The packets to the server in TCP connections.
    bool cut = false;  ///< No packet arrives.

private:
    struct Side {
        Router& router;
        Address address;
        std::unique_ptr<PathFinder> finder;
        std::vector<Bytes> received{};
    };

    std::unique_ptr<PathFinder> makeFinder(PathSettings settings, const Address& address) {
        settings.local = {address};
        return std::make_unique<PathFinder>(std::move(settings), now);
    }

    void send(Side& side, const std::deque<Datagram>& out) {
        for (const Datagram& item : out) {
            if (item.to == kTunnel) {
                ++tunneled;
                internet_.send(tunnelAddress(&side == &*sides_[0] ? 0 : 1), kServer, item.data);
            } else {
                side.router.send(side.address, item.to, item.data);
            }
        }
    }

    void receive(Side& side, const Address& from, const Bytes& data) {
        if (cut) return;
        if (auto inner = side.finder->receive(from, data, now)) side.received.push_back(std::move(*inner));
    }

    static inline const Address kServer = ipv4(198, 51, 100, 1, 3478);
    static inline const Address kClientAddress = ipv4(192, 168, 1, 10, 4000);
    static inline const Address kServerAddress = ipv4(192, 168, 1, 11, 5000);

    Internet internet_;

public:
    StunServer stun;

private:
    Router clientRouter_;
    std::optional<Router> serverRouter_;
    std::optional<Side> sides_[2];
};

}  // namespace

TEST_CASE("Two computers behind one router use the local network") {
    World world(RouterKind::SamePort, std::nullopt);
    world.connect();
    CHECK(world.exchange());
    CHECK(world.client().kind() == CandidateKind::Local);
}

TEST_CASE("The path depends on the two routers") {
    constexpr RouterKind kKinds[] = {RouterKind::Open, RouterKind::SameAddress, RouterKind::SamePort, RouterKind::Changing, RouterKind::Blocked};
    for (const RouterKind client : kKinds) {
        for (const RouterKind server : kKinds) {
            CAPTURE(static_cast<int>(client));
            CAPTURE(static_cast<int>(server));
            World world(client, server);
            world.connect();
            CHECK(world.exchange());
            // No direct path is possible if one router changes its port, and the other one examines the port.
            const auto strict = [](RouterKind kind) { return kind == RouterKind::SamePort || kind == RouterKind::Changing; };
            const bool blocked = client == RouterKind::Blocked || server == RouterKind::Blocked;
            const bool relayed = blocked || (client == RouterKind::Changing && strict(server)) ||
                                 (server == RouterKind::Changing && strict(client));
            CHECK((world.client().kind() == CandidateKind::Relay) == relayed);
            CHECK((world.server().kind() == CandidateKind::Relay) == relayed);

            // The path stays open, also when the permissions of the server end.
            world.run(15min);
            CHECK(world.exchange());
        }
    }
}

TEST_CASE("The relay-only mode does not tell the addresses of the computer") {
    World world(RouterKind::Open, RouterKind::Open, [](PathSettings& settings) { settings.relayOnly = true; });
    world.connect();
    CHECK(world.exchange());
    CHECK(world.client().kind() == CandidateKind::Relay);
    for (const Candidate& item : world.client().offer().candidates) CHECK(item.kind == CandidateKind::Relay);
}

TEST_CASE("A computer that cannot use UDP reaches the relay server with TCP") {
    const auto addTunnel = [](PathSettings& settings) { settings.relays.push_back({World::kTunnel, "user", "secret"}); };
    for (const RouterKind server : {RouterKind::SamePort, RouterKind::TcpOnly}) {
        World world(RouterKind::TcpOnly, server, addTunnel);
        world.run(4s);  // The requests with UDP get no answer.
        world.connect();
        CHECK(world.exchange());
        CHECK(world.client().kind() == CandidateKind::Relay);
        world.run(15min);
        CHECK(world.exchange());
    }
    // UDP is better if it is possible.
    World world(RouterKind::Blocked, RouterKind::Blocked, addTunnel);
    world.connect();
    world.tunneled = 0;
    CHECK(world.exchange());
    CHECK(world.tunneled == 0);
    for (const Candidate& item : world.client().offer().candidates) {
        CHECK(item.address.ip != World::tunnelAddress(0).ip);
    }
}

TEST_CASE("A computer with no relay server finds no path through strict routers") {
    World world(RouterKind::Changing, RouterKind::SamePort, [](PathSettings& settings) { settings.relays.clear(); });
    world.connect();
    CHECK_FALSE(world.client().connected());
}

TEST_CASE("The user learns that the password of the relay server is incorrect") {
    World world(RouterKind::SamePort, RouterKind::SamePort, [](PathSettings& settings) { settings.relays[0].password = "other"; });
    world.connect();
    CHECK(world.exchange());  // The direct path is not affected.
    CHECK(world.client().problems().find("password") != std::string::npos);
}

TEST_CASE("The relay continues after the server wants a new number") {
    World world(RouterKind::Blocked, RouterKind::Blocked);
    world.stun.oldNonce = true;
    world.connect();
    CHECK(world.exchange());
    world.stun.oldNonce = true;
    world.run(10min);
    CHECK(world.exchange());
    CHECK(world.stun.relayed > 0);
}

TEST_CASE("The path comes back after a break of the network") {
    World world(RouterKind::SamePort, RouterKind::SamePort);
    world.connect();
    REQUIRE(world.exchange());
    world.cut = true;
    world.run(25s);
    world.cut = false;
    world.run(25s);
    CHECK(world.exchange());
}

TEST_CASE("A computer without answers from the servers gives its offer after some seconds") {
    PathSettings settings;
    settings.local = {ipv4(10, 0, 0, 1, 1)};
    settings.stun = {ipv4(198, 51, 100, 1, 3478)};
    const Time start{1h};
    PathFinder finder(settings, start);
    std::deque<Datagram> out;
    finder.next(out, start);
    CHECK(out.size() == 1);
    CHECK_FALSE(finder.gathered(start + 1s));
    CHECK(finder.gathered(start + 3s));
    CHECK(finder.offer().candidates.size() == 1);
}
