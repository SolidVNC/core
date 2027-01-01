// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for the packets, the offers and the gateway messages of direct connections.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "gateway_messages.h"
#include "path_finder.h"
#include "solidvnc/base/error.h"
#include "transport.h"
#include "turn_tunnel.h"

using namespace solidvnc;
using namespace solidvnc::p2p;

namespace {

constexpr Time kStart{std::chrono::hours(1)};

/**
 * Read a STUN message, and write it again.
 * @param data  The message.
 */
void testStun(ByteView data) {
    const auto message = StunMessage::parse(data);
    if (!message) return;
    static_cast<void>(message->address(StunAttribute::XorMappedAddress));
    static_cast<void>(message->address(StunAttribute::MappedAddress));
    static_cast<void>(message->number(StunAttribute::Lifetime));
    static_cast<void>(message->errorCode());
    static_cast<void>(message->verify(viewOf("key")));
    if (!StunMessage::parse(message->encode())) std::abort();
}

/**
 * Use the data as an offer.
 * @param data  The text.
 */
void testOffer(ByteView data) {
    try {
        const Offer offer = Offer::parse({reinterpret_cast<const char*>(data.data()), data.size()});
        if (Offer::parse(offer.toText()).candidates != offer.candidates) std::abort();
    } catch (const ProtocolError&) {
        // The text is not an offer.
    }
}

/**
 * Use the data as messages of a gateway.
 * @param data  The text.
 */
void testGateway(ByteView data) {
    /** A source for the reader. */
    struct Source final : InputStream {
        ByteView data;
        std::size_t readSome(std::span<std::uint8_t> out) override {
            const std::size_t size = std::min(out.size(), data.size());
            std::copy_n(data.begin(), size, out.begin());
            data = data.subspan(size);
            return size;
        }
    } source;
    source.data = data;
    GatewayReader reader(source);
    try {
        while (const auto message = reader.next()) {
            DirectOptions options;
            addServers(*message, "gateway", options);
        }
    } catch (const ProtocolError&) {
        // The message is not correct.
    }
}

/**
 * Use the data as the bytes of a TCP connection with a TURN server.
 * @param data  The bytes. The first one is the size of the parts.
 */
void testFrames(ByteView data) {
    const std::size_t part = data[0] + 1U;
    data = data.subspan(1);
    TurnFrames frames;
    try {
        while (!data.empty()) {
            const std::size_t size = std::min(part, data.size());
            frames.add(data.first(size));
            data = data.subspan(size);
            while (frames.next()) {}
        }
    } catch (const ProtocolError&) {
        // The bytes are not packets.
    }
}

/**
 * Give packets to a connection that also sends data.
 * @param data  The packets without their secret. Each one starts with its size.
 */
void testTransport(ByteView data) {
    constexpr Token kToken{1, 2, 3};
    Transport transport(kToken, kToken);
    transport.write(Bytes(20'000, 1));
    Time now = kStart;
    Bytes packet, out(1000);
    while (data.size() > 2) {
        const std::size_t size = std::min<std::size_t>(data[0], data.size() - 1);
        Bytes input(data.begin() + 1, data.begin() + 1 + static_cast<std::ptrdiff_t>(size));
        data = data.subspan(1 + size);
        if (!input.empty()) input.insert(input.begin() + 1, kToken.begin(), kToken.end());
        now += std::chrono::milliseconds(size);
        transport.receive(input, now);
        for (int i = 0; i < 10 && transport.nextPacket(packet, now); ++i) {
            if (packet.size() > kMaxPacket) std::abort();
        }
        transport.read(out);
        static_cast<void>(transport.nextTime());
    }
}

/**
 * Give packets to the search for a path.
 * @param data  The packet. The first byte selects the sender.
 */
void testPaths(ByteView data) {
    Address server, other;
    server.ip = {198, 51, 100, 1};
    other.ip = {203, 0, 113, 1};
    server.port = other.port = 3478;
    PathSettings settings;
    settings.local = settings.stun = {server};
    settings.relays = {{server, "user", "password"}};
    PathFinder finder(settings, kStart);
    finder.receive((data[0] & 1) != 0 ? server : other, data.subspan(1), kStart);
    std::deque<Datagram> out;
    finder.next(out, kStart);
}

}  // namespace

/**
 * Do one test.
 * @param data  The first byte selects the part. The others are its data.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size < 2) return 0;
    const ByteView input(data + 1, size - 1);
    switch (data[0] % 6) {
        case 0: testStun(input); break;
        case 1: testOffer(input); break;
        case 2: testTransport(input); break;
        case 3: testPaths(input); break;
        case 4: testGateway(input); break;
        case 5: testFrames(input); break;
    }
    return 0;
}
