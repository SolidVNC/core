// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>

#include "expander.h"
#include "ica_server.h"
#include "layers.h"
#include "screens.h"
#include "solidvnc/base/error.h"

using namespace solidvnc;
using namespace solidvnc::ica;
using namespace solidvnc::test;

namespace {

/**
 * Compress packets and expand them, and compare the results.
 * @param packets  The packets.
 */
void checkRoundTrip(const std::vector<Bytes>& packets) {
    Compressor compressor;
    Expander expander;
    for (std::size_t i = 0; i < packets.size(); ++i) {
        CAPTURE(i);
        Bytes result;
        expander.expand(compressor.compress(packets[i]), result);
        REQUIRE(result == packets[i]);
    }
}

}  // namespace

TEST_CASE("The expander gives the original data") {
    checkRoundTrip({{'a'}, {'a', 'a', 'a', 'a', 'a', 'a'}, {}, {'a', 'b', 'a', 'b', 'a', 'b', 'a'}});

    Random random(7);
    // A small alphabet makes long strings. A large one fills the dictionary many times.
    for (const int alphabet : {1, 2, 5, 40, 256}) {
        std::vector<Bytes> packets;
        // Some of the packets end exactly when the dictionary is full.
        for (int i = 0; i < 400; ++i) {
            Bytes packet(static_cast<std::size_t>(random.below(600)));
            for (std::uint8_t& byte : packet) byte = static_cast<std::uint8_t>(random.below(alphabet));
            packets.push_back(packet);
        }
        CAPTURE(alphabet);
        checkRoundTrip(packets);
    }
}

TEST_CASE("The expander refuses a code that is not in the dictionary") {
    Expander expander;
    Bytes result;
    // The first code cannot be a string.
    CHECK_THROWS_AS(expander.expand(Bytes{0x80, 0}, result), ProtocolError);
}

TEST_CASE("The expander accepts all data without a failure") {
    Random random(3);
    for (int i = 0; i < 2000; ++i) {
        Bytes data(static_cast<std::size_t>(random.below(300)));
        for (std::uint8_t& byte : data) byte = static_cast<std::uint8_t>(random.next());
        Expander expander;
        Bytes result;
        try {
            expander.expand(data, result);
        } catch (const ProtocolError&) {
        }
    }
}

TEST_CASE("The Basic encryption agrees with a real connection") {
    const auto layer = makeBasicEncryption(kTestKey);
    Bytes data{1, 2};
    layer->send(data);
    // There is no encryption before the two computers have the key.
    CHECK(data == Bytes{0, 1, 2});

    Bytes start{2, 0};
    const Layer::Received received = layer->receive(start);
    CHECK_FALSE(received.hasData);
    CHECK(received.needsAnswer);
    CHECK(layer->answer() == Bytes{4, 0, kTestKey});

    // WinFrame 1.6 and its client sent these bytes for the start of the compression.
    Bytes fromServer{1, 0x47};
    CHECK(layer->receive(fromServer).hasData);
    CHECK(fromServer == Bytes{4});
    Bytes toServer{4};
    layer->send(toServer);
    CHECK(toServer == Bytes{1, 0x47});
}

TEST_CASE("The Basic encryption changes its mode") {
    for (const int mode : {6, 7}) {
        CAPTURE(mode);
        // One layer makes the data for the other one, because the two directions are the same.
        const auto client = makeBasicEncryption(kTestKey);
        const auto server = makeBasicEncryption(kTestKey);
        for (const auto& layer : {client.get(), server.get()}) {
            Bytes start{2, 0};
            layer->receive(start);
            layer->answer();
        }
        const std::string_view name = mode == 6 ? "OffCrypt " : "PermCrypt";
        Bytes message(64);
        std::copy(name.begin(), name.end(), message.end() - std::ssize(name));
        server->send(message);
        message[0] = static_cast<std::uint8_t>(mode);

        Bytes damaged = message;
        damaged.pop_back();
        // A message that is not correct does not change the mode. It changes the next bytes.
        CHECK_FALSE(makeBasicEncryption(kTestKey)->receive(damaged).needsAnswer);

        CHECK(client->receive(message).needsAnswer);
        const Bytes answer = client->answer();
        CHECK(answer.size() == 65);
        CHECK(answer[0] == mode);
        Bytes data{5, 6, 7};
        client->send(data);
        CHECK(data.size() == 3);
        CHECK((data == Bytes{5, 6, 7}) == (mode == 6));
    }
}

TEST_CASE("The compression layer starts and expands") {
    const auto layer = makeCompression();
    Bytes start{4};
    Layer::Received received = layer->receive(start);
    CHECK(received.needsAnswer);
    CHECK_FALSE(received.hasData);
    CHECK(layer->answer() == Bytes{4});

    const Bytes original{'h', 'e', 'l', 'l', 'o', 'h', 'e', 'l', 'l', 'o'};
    Bytes data = Compressor().compress(original);
    data.insert(data.begin(), 1);
    CHECK(layer->receive(data).hasData);
    CHECK(data == original);

    Bytes plain{0, 1, 2};
    CHECK(layer->receive(plain).hasData);
    CHECK(plain == Bytes{1, 2});
    layer->send(plain);
    CHECK(plain == Bytes{0, 1, 2});

    Bytes empty;
    CHECK_THROWS_AS(layer->receive(empty), ProtocolError);
}
