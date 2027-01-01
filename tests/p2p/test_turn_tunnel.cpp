// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <future>

#include "solidvnc/base/error.h"
#include "solidvnc/base/tcp_listener.h"
#include "solidvnc/tls/tls_stream.h"
#include "turn_tunnel.h"

using namespace solidvnc;
using namespace solidvnc::p2p;
using namespace std::chrono_literals;

namespace {

/** The data of a channel, and the same data with the padding for TCP. */
const Bytes kData{0x40, 0, 0, 5, 1, 2, 3, 4, 5};
const Bytes kPadded{0x40, 0, 0, 5, 1, 2, 3, 4, 5, 0, 0, 0};

/** Make a STUN message with 4 bytes after its header. */
Bytes stunMessage() {
    Bytes message(24, 7);
    message[0] = 0;
    message[2] = 0;
    message[3] = 4;
    return message;
}

}  // namespace

TEST_CASE("The bytes of a TCP connection become packets") {
    Bytes bytes = kPadded;
    const Bytes stun = stunMessage();
    bytes.insert(bytes.end(), stun.begin(), stun.end());
    bytes.insert(bytes.end(), kPadded.begin(), kPadded.end());
    for (const std::size_t part : {1, 5, 100}) {
        TurnFrames frames;
        std::vector<Bytes> packets;
        for (ByteView rest = bytes; !rest.empty(); rest = rest.subspan(std::min(part, rest.size()))) {
            frames.add(rest.first(std::min(part, rest.size())));
            while (auto packet = frames.next()) packets.push_back(std::move(*packet));
        }
        CHECK(packets == std::vector<Bytes>{kData, stun, kData});
    }
    for (const Bytes& incorrect : {Bytes{0x80, 0, 0, 0}, Bytes{0x40, 0, 0xFF, 0}, Bytes{0, 1, 0x20, 0}}) {
        TurnFrames frames;
        frames.add(incorrect);
        CHECK_THROWS_AS(frames.next(), ProtocolError);
    }
}

TEST_CASE("The tunnel sends and receives packets") {
    for (const bool encrypted : {false, true}) {
        CAPTURE(encrypted);
        TcpListener listener({"127.0.0.1", 0});
        std::promise<void> arrived;
        TurnTunnel tunnel({"127.0.0.1", listener.port()}, encrypted, [&] { arrived.set_value(); });
        tunnel.send(kData);  // The tunnel keeps this packet until it has a connection.
        const auto tcp = listener.accept();
        std::unique_ptr<tls::TlsStream> secure;
        if (encrypted) secure = tls::TlsStream::accept(*tcp, tls::Credentials::generate("turn"));
        Stream& stream = encrypted ? static_cast<Stream&>(*secure) : *tcp;
        Bytes received;
        while (received.size() < kPadded.size()) {
            Bytes part(100);
            const std::size_t size = stream.readSome(part);
            REQUIRE(size > 0);
            received.insert(received.end(), part.begin(), part.begin() + static_cast<std::ptrdiff_t>(size));
        }
        CHECK(received == kPadded);
        CHECK_FALSE(tunnel.receive().has_value());
        stream.write(kPadded);
        REQUIRE(arrived.get_future().wait_for(10s) == std::future_status::ready);
        CHECK(tunnel.receive() == kData);
    }
}

TEST_CASE("The tunnel ends also if the server does nothing") {
    TcpListener listener({"127.0.0.1", 0});
    const std::uint16_t port = listener.port();
    TurnTunnel silent({"127.0.0.1", port}, true, [] {});
    TurnTunnel refused({"127.0.0.1", 1}, false, [] {});
    for (int i = 0; i < 1000; ++i) silent.send(Bytes(1000));  // More than the limit.
    std::this_thread::sleep_for(50ms);
}
