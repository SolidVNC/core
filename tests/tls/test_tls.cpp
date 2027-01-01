// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>
#include <future>
#include <sstream>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

#include "crypto.h"
#include "pipe.h"
#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/error.h"
#include "solidvnc/tls/tls_stream.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/** Two computers with an encrypted connection. */
struct Pair {
    /**
     * Connect the computers.
     * @param credentials  The certificate of the server.
     * @param client       The settings of the client.
     * @param server       The settings of the server.
     */
    explicit Pair(const tls::Credentials& credentials, const tls::ClientSettings& client = {},
                  const tls::ServerSettings& server = {}) {
        std::tie(clientPipe, serverPipe) = makePipe();
        auto accepted = std::async(std::launch::async, [&] {
            return tls::TlsStream::accept(*serverPipe, credentials, server);
        });
        clientStream = tls::TlsStream::connect(*clientPipe, client);
        serverStream = accepted.get();
    }

    std::unique_ptr<Stream> clientPipe, serverPipe;
    std::unique_ptr<tls::TlsStream> clientStream, serverStream;
};

/**
 * Make test data.
 * @param size  The number of bytes.
 */
std::vector<std::uint8_t> pattern(std::size_t size) {
    std::vector<std::uint8_t> data(size);
    std::uint32_t value = 1;
    for (std::uint8_t& byte : data) {
        value = value * 1664525 + 1013904223;
        byte = static_cast<std::uint8_t>(value >> 24);
    }
    return data;
}

}  // namespace

TEST_CASE("Two SolidVNC computers use TLS 1.3 with a 256-bit key") {
    const tls::Credentials credentials = tls::Credentials::generate("office-pc");
    const Pair pair(credentials);
    // The cipher is different on processors without AES instructions.
    CHECK(pair.clientStream->description().substr(0, 17) == "TLS 1.3, 256-bit ");
    CHECK(pair.serverStream->description() == pair.clientStream->description());
    CHECK(pair.clientStream->keyBits() == 256);

    const std::optional<ServerIdentity> seen = pair.clientStream->identity();
    REQUIRE(seen);
    CHECK(seen->subject == "office-pc");
    CHECK(seen->fingerprint.size() == 95);
    CHECK(seen->fingerprint == credentials.identity().fingerprint);
    CHECK(seen->catchphrase == credentials.identity().catchphrase);
    CHECK(std::count(seen->catchphrase.begin(), seen->catchphrase.end(), ' ') == 4);
    CHECK_FALSE(pair.serverStream->identity());
    // The key is a DER sequence. The server does not know a key of the client.
    const std::vector<std::uint8_t> key = pair.clientStream->publicKey();
    REQUIRE(key.size() > 50);
    CHECK(key[0] == 0x30);
    CHECK(pair.serverStream->publicKey().empty());
}

TEST_CASE("The encrypted stream keeps the data in the two directions at the same time") {
    const tls::Credentials credentials = tls::Credentials::generate("test");
    Pair pair(credentials);
    const std::vector<std::uint8_t> data = pattern(3'000'000);
    const auto send = [&](Stream& stream) {
        std::span<const std::uint8_t> rest(data);
        for (std::size_t size = 1; !rest.empty(); size = size * 3 + 1) {
            const std::size_t count = std::min(size, rest.size());
            stream.write(rest.first(count));
            rest = rest.subspan(count);
        }
    };
    const auto receive = [&](Stream& stream) {
        ByteReader reader(stream);
        std::vector<std::uint8_t> got(data.size());
        reader.read(got);
        return got == data;
    };
    std::thread serverWriter([&] { send(*pair.serverStream); });
    std::thread clientWriter([&] { send(*pair.clientStream); });
    auto serverCorrect = std::async(std::launch::async, [&] { return receive(*pair.serverStream); });
    CHECK(receive(*pair.clientStream));
    CHECK(serverCorrect.get());
    serverWriter.join();
    clientWriter.join();
}

TEST_CASE("A changed byte stops the connection") {
    const tls::Credentials credentials = tls::Credentials::generate("test");
    Pair pair(credentials);
    // A record with application data that has no correct signature.
    std::vector<std::uint8_t> record{0x17, 0x03, 0x03, 0x00, 0x40};
    record.resize(5 + 0x40, 0x55);
    pair.serverPipe->write(record);
    std::uint8_t byte = 0;
    CHECK_THROWS_AS(pair.clientStream->readSome({&byte, 1}), EncryptionError);
}

TEST_CASE("A stop ends a read that waits") {
    const tls::Credentials credentials = tls::Credentials::generate("test");
    Pair pair(credentials);
    std::thread stopper([&] { pair.clientStream->shutdown(); });
    std::uint8_t byte = 0;
    CHECK(pair.clientStream->readSome({&byte, 1}) == 0);
    stopper.join();
}

TEST_CASE("A computer that does not know TLS gives an encryption error") {
    auto [client, server] = makePipe();
    const std::string text = "RFB 003.008\n and more text";
    server->write({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
    CHECK_THROWS_AS(tls::TlsStream::connect(*client, {}), EncryptionError);
}

TEST_CASE("The certificate and the key stay the same in PEM text") {
    const tls::Credentials first = tls::Credentials::generate("a,b=c \xC3\xA9");
    const tls::Credentials second = tls::Credentials::fromPem(first.certificatePem(),
                                                              first.keyPem());
    CHECK(second.identity().fingerprint == first.identity().fingerprint);
    CHECK(second.identity().subject == "a-b-c---");
    CHECK(Pair(second).clientStream->identity()->fingerprint == first.identity().fingerprint);

    const tls::Credentials other = tls::Credentials::generate("test");
    CHECK(other.identity().fingerprint != first.identity().fingerprint);
    CHECK_THROWS_AS(tls::Credentials::fromPem(first.certificatePem(), other.keyPem()),
                    EncryptionError);
    CHECK_THROWS_AS(tls::Credentials::fromPem("nothing", first.keyPem()), EncryptionError);
}

TEST_CASE("The catchphrase of a certificate never changes") {
    // tests/tls/catchphrase.py calculated these values with different code.
    constexpr std::string_view kText = "example certificate";
    tls::useCrypto();
    const ServerIdentity identity = tls::makeIdentity(
        {reinterpret_cast<const unsigned char*>(kText.data()), kText.size()}, "example");
    CHECK(identity.fingerprint ==
          "60:A3:FC:80:CD:8D:08:7B:C8:16:8F:65:70:26:9D:C5:"
          "00:86:3B:33:74:24:A0:7A:A7:1B:9A:10:4D:C2:5C:7F");
    CHECK(identity.catchphrase == "spender overuse backed pants unbalance");
}

TEST_CASE("The identity of a PEM certificate is the same as that of the connection") {
    const tls::Credentials credentials = tls::Credentials::generate("office");
    const std::string first = credentials.certificatePem();
    const ServerIdentity expected = credentials.identity();
    std::string windows;
    for (const char c : first) {
        if (c == '\n') windows += '\r';
        windows += c;
    }
    const std::string chain = first + tls::Credentials::generate("other").certificatePem();
    for (const std::string& text : {first, windows, chain}) {
        const ServerIdentity identity = tls::identityFromPem(text);
        CHECK(identity.fingerprint == expected.fingerprint);
        CHECK(identity.catchphrase == expected.catchphrase);
        CHECK(identity.subject == "office");
    }
    CHECK_THROWS_AS(tls::identityFromPem("no certificate"), EncryptionError);
}

TEST_CASE("The list of known servers finds a changed certificate") {
    const ServerIdentity first = tls::Credentials::generate("a").identity();
    const ServerIdentity second = tls::Credentials::generate("a").identity();
    KnownServers known;
    CHECK(known.check("office pc:1", first) == KnownServers::Match::New);
    known.remember("office pc:1", first);

    std::stringstream file;
    known.save(file);
    KnownServers loaded;
    loaded.load(file);
    CHECK(loaded.check("office pc:1", first) == KnownServers::Match::Same);
    CHECK(loaded.check("office pc:1", second) == KnownServers::Match::Changed);
    CHECK(loaded.check("office pc", first) == KnownServers::Match::New);
    CHECK(loaded.knows("office pc:1"));
    loaded.forget("office pc:1");
    CHECK(loaded.check("office pc:1", first) == KnownServers::Match::New);

    std::istringstream damaged("AB:CD office\n");
    CHECK_THROWS_AS(loaded.load(damaged), std::runtime_error);
    CHECK_THROWS_AS(known.remember("a\nb", first), std::invalid_argument);
}
