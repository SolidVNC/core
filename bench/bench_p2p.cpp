// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Compares the methods for the speed of a direct connection in simulated networks.
#include <chrono>
#include <cstdio>

#include "network_simulator.h"

namespace {

using namespace solidvnc;
using namespace std::chrono_literals;

/** A network for the comparison. */
struct Network {
    const char* name;
    test::LinkOptions link;
};

constexpr double kMbit = 1e6 / 8;

const Network kNetworks[] = {
    {"Fiber, 100 Mbit/s, 20 ms", {100 * kMbit, 10ms, 250'000}},
    {"Far away, 100 Mbit/s, 150 ms", {100 * kMbit, 75ms, 1'000'000}},
    {"Cable upload, 20 Mbit/s, full buffers", {20 * kMbit, 15ms, 1'000'000}},
    {"DSL upload, 5 Mbit/s, full buffers", {5 * kMbit, 20ms, 500'000}},
    {"Radio, 30 Mbit/s, 1 % loss", {30 * kMbit, 20ms, 300'000, 0.01, 5ms}},
    {"Bad radio, 10 Mbit/s, 5 % loss", {10 * kMbit, 50ms, 200'000, 0.05, 10ms}},
    {"Small buffer, 50 Mbit/s", {50 * kMbit, 25ms, 30'000}},
    {"Modem, 50 kbit/s", {0.05 * kMbit, 100ms, 16'000}},
};

/**
 * Send data for a time.
 * @param network  The network.
 * @param methods  The connections.
 * @return The speed of each connection in Mbit/s, and the delay in the router in milliseconds.
 */
std::pair<std::vector<double>, double> measure(const Network& network, std::vector<test::Connection> connections) {
    constexpr auto kTime = 60s;
    test::Link up(network.link, 1), down(network.link, 2);
    const std::vector<std::uint8_t> data(256 * 1024);
    std::vector<std::uint8_t> out(256 * 1024);
    std::vector<double> bytes(connections.size());
    p2p::Time now{1h};
    const p2p::Time end = now + kTime;
    test::simulate(connections, up, down, now, [&](p2p::Time time) {
        for (std::size_t i = 0; i < connections.size(); ++i) {
            connections[i].server->write(data);
            bytes[i] += static_cast<double>(connections[i].client->read(out));
        }
        return time < end;
    });
    for (double& value : bytes) value = value / std::chrono::duration<double>(kTime).count() / kMbit;
    return {bytes, down.queueDelay() * 1000};
}

/**
 * Make some connections with one method.
 * @param count  The number.
 */
template <class Control>
std::vector<test::Connection> sides(int count) {
    std::vector<test::Connection> result;
    for (int i = 0; i < count; ++i) result.push_back(test::connectSides<Control>());
    return result;
}

}  // namespace

/** Compare the methods. */
int main() {
    std::printf("%-40s %20s %20s %26s\n", "Mbit/s and router delay in ms", "RateControl", "CubicControl", "RateControl beside Cubic");
    for (const Network& network : kNetworks) {
        const auto rate = measure(network, sides<p2p::RateControl>(1));
        const auto cubic = measure(network, sides<p2p::CubicControl>(1));
        std::vector<test::Connection> mixed;
        mixed.push_back(test::connectSides<p2p::RateControl>());
        mixed.push_back(test::connectSides<p2p::CubicControl>());
        const auto both = measure(network, std::move(mixed));
        std::printf("%-40s %9.2f %7.0f ms %9.2f %7.0f ms %9.2f and %9.2f\n", network.name, rate.first[0], rate.second,
                    cubic.first[0], cubic.second, both.first[0], both.first[1]);
    }

    // The time of the processor for 1 Gbit, without the network.
    const Network fast{"", {1e10, 1ms, 100'000'000}};
    const auto start = std::chrono::steady_clock::now();
    const double speed = measure(fast, sides<p2p::CubicControl>(1)).first[0];
    const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
    std::printf("The processor can send and receive %.0f Mbit/s\n", speed * 60 / time.count());
    return 0;
}
