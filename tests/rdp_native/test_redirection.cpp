// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>
#include <thread>

#include "pipe.h"
#include "rdp_server.h"
#include "redirection.h"
#include "screens.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/base/text.h"
#include "solidvnc/rdp/native_session.h"

using namespace solidvnc;
using namespace solidvnc::test;
using rdp::Bytes;
using rdp::ByteView;
using rdp::PduWriter;
using rdp::Redirection;

namespace {

// The flags of the parts, in the sequence of the message.
constexpr std::uint32_t kAddress = 1, kToken = 2, kUser = 4, kDomain = 8, kPassword = 0x10;
constexpr std::uint32_t kFullName = 0x100, kShortName = 0x200, kGuid = 0x8000, kCertificate = 0x10000;
constexpr std::uint32_t kAddresses = 0x800, kSealed = 0x4000, kStay = 0x80;

/**
 * Make UTF-16 text with a 0 at the end.
 * @param text  The text.
 */
Bytes wide(std::string_view text) {
    Bytes out = rdp::toUtf16(text);
    out.insert(out.end(), {0, 0});
    return out;
}

/**
 * Make the message of a server, from its flags.
 * @param flags  The flags.
 * @param parts  The parts that have data, in the sequence of the specification.
 */
Bytes redirect(std::uint32_t flags, const std::vector<Bytes>& parts) {
    PduWriter out;
    for (const Bytes& part : parts) out.le32(static_cast<std::uint32_t>(part.size())).add(part);
    PduWriter message;
    message.le16(0x400).le16(static_cast<std::uint32_t>(out.size() + 12)).le32(7).le32(flags);
    message.add(out.data());
    return {message.data().begin(), message.data().end()};
}

/**
 * Put a certificate in its container.
 * @param credentials  The certificate.
 */
Bytes containerOf(const tls::Credentials& credentials) {
    std::string code;
    const std::string pem = credentials.certificatePem();
    for (std::size_t start = pem.find('\n') + 1; pem[start] != '-'; start = pem.find('\n', start) + 1) {
        code += pem.substr(start, pem.find('\n', start) - start);
    }
    std::replace(code.begin(), code.end(), '+', '-');
    std::replace(code.begin(), code.end(), '/', '_');
    while (code.back() == '=') code.pop_back();
    const Bytes certificate = fromBase64Url(code).value();
    PduWriter out;
    out.le32(3).le32(1).le32(2).le16(0);  // A different property comes first.
    out.le32(32).le32(1).le32(static_cast<std::uint32_t>(certificate.size())).add(certificate);
    std::string text = toBase64Url(out.data());
    std::replace(text.begin(), text.end(), '-', '+');
    std::replace(text.begin(), text.end(), '_', '/');
    return wide(text + std::string((4 - text.size() % 4) % 4, '='));
}

/** Put the message in the message of a session. */
PduWriter shareOf(const Bytes& message) {
    PduWriter out;
    out.le16(static_cast<std::uint32_t>(message.size() + 9)).le16(0x1A).le16(1002).le16(0);
    out.add(message).u8(0);
    return out;
}

/** Counts the questions to the user. */
class Viewer final : public SessionListener {
public:
    bool onSecurity(const SecurityInfo&) override { return true; }
    bool onIdentity(const ServerIdentity& identity) override {
        identities.push_back(identity.fingerprint);
        return true;
    }
    std::optional<Credentials> onCredentials(const CredentialRequest&) override {
        ++questions;
        return Credentials{"DOMAIN\\user", "password"};
    }
    void onUpdate(const Framebuffer& image, const std::vector<Rect>&) override { picture = image; }

    std::vector<std::string> identities;
    int questions = 0;
    Framebuffer picture;
};

/** One computer of a group. */
struct Computer {
    tls::Credentials credentials = tls::Credentials::generate("member");
    std::uint8_t method = 1;
    Bytes data;
    ClientStart client{};
};

constexpr Size kSize{40, 30};

/** A group of computers, and a client that connects to them. */
class Group {
public:
    /** Stop all of the computers. */
    ~Group() { join(); }

    /**
     * Operate a session. The first computer gets the first connection.
     * @param computers  The computers, in the sequence of the connections.
     */
    SessionResult play(std::vector<Computer>& computers) {
        const auto connect = [&](const Endpoint& endpoint) -> std::unique_ptr<Stream> {
            addresses.push_back(endpoint);
            if (endpoint.host == "broken") throw NetworkError("No answer.");
            REQUIRE(used_ < computers.size());
            Computer& computer = computers[used_++];
            auto [client, server] = makePipe();
            threads_.emplace_back([&computer, stream = std::move(server)] {
                computer.client = serveSecurely(*stream, computer.credentials,
                                                securityAnswer(2, computer.method), computer.data);
            });
            return std::move(client);
        };
        rdp::NativeSession session({"first", 3390}, connect, viewer);
        const SessionResult result = session.run();
        join();
        return result;
    }

    Viewer viewer;
    std::vector<Endpoint> addresses;  ///< The addresses that the client tried.

private:
    /** Wait for the threads. */
    void join() {
        for (std::thread& thread : threads_) thread.join();
        threads_.clear();
    }

    std::size_t used_ = 0;
    std::vector<std::thread> threads_;
};

/** Get the data of a computer that shows a picture. */
Bytes pictureData() { return RdpServer(kSize, 32).draw(textScreen(kSize)).data(); }

/**
 * Get the data of a computer that sends the client away.
 * @param message  The message.
 */
Bytes redirectData(const Bytes& message) {
    return RdpServer(kSize, 32).send(shareOf(message)).data();
}

/** Tell if the data of a client contains some bytes. */
bool contains(const Bytes& data, const Bytes& part) {
    return std::search(data.begin(), data.end(), part.begin(), part.end()) != data.end();
}

}  // namespace

TEST_CASE("The client reads the destination that an RDP server gives") {
    PduWriter addresses;
    addresses.le32(2);
    for (const char* address : {"10.0.0.2", "10.0.0.3"}) {
        const Bytes text = wide(address);
        addresses.le32(static_cast<std::uint32_t>(text.size())).add(text);
    }
    const Bytes list(addresses.data().begin(), addresses.data().end());
    Bytes message = redirect(
        kAddress | kUser | kDomain | kPassword | kFullName | kShortName | kAddresses,
        {wide("10.0.0.2"), wide("sam"), wide("TEST"), wide("secret"), wide("pc.test"), wide("PC"), list});
    message.insert(message.end(), 8, 0xC0);
    const auto target = rdp::readRedirection(rdp::PduReader(message));
    REQUIRE(target);
    CHECK(target->sessionId == 7);
    CHECK(target->endpoints({"first", 3390}) ==
          std::vector<Endpoint>{{"10.0.0.2", 3390}, {"10.0.0.3", 3390}, {"pc.test", 3390}, {"PC", 3390}});
    rdp::Account account = rdp::makeAccount({"user", "password"});
    target->change(account);
    CHECK(account.user == rdp::toUtf16("sam"));
    CHECK(account.domain == rdp::toUtf16("TEST"));
    CHECK(account.password == rdp::toUtf16("secret"));

    // Each message that is too short is an error, and not a failure of the program.
    for (std::size_t size = 0; size < message.size() - 8; ++size) {
        CHECK_THROWS_AS(rdp::readRedirection(rdp::PduReader(ByteView(message).first(size))), ProtocolError);
    }
    CHECK_FALSE(rdp::readRedirection(rdp::PduReader(redirect(kStay | kUser, {wide("sam")}))));
    CHECK_THROWS_AS(rdp::readRedirection(rdp::PduReader(redirect(kCertificate, {wide("no!")}))),
                    ProtocolError);
}

TEST_CASE("An RDP session follows the server to a different computer") {
    const Bytes message = redirect(kAddress | kUser | kFullName,
                                   {wide("broken"), wide("sam"), wide("second")});
    std::vector<Computer> computers(2);
    computers[0].data = redirectData(message);
    computers[1].data = pictureData();
    Group group;
    CHECK(group.play(computers).reason == EndReason::ServerClosed);
    CHECK(group.addresses == std::vector<Endpoint>{{"first", 3390}, {"broken", 3390}, {"second", 3390}});
    CHECK(samePicture(group.viewer.picture, textScreen(kSize)));
    // The user examines each certificate.
    CHECK(group.viewer.identities == std::vector{computers[0].credentials.identity().fingerprint,
                                                 computers[1].credentials.identity().fingerprint});
    CHECK(contains(computers[0].client.data, wide("user")));
    CHECK(contains(computers[1].client.data, wide("sam")));
    CHECK_FALSE(contains(computers[1].client.data, wide("user")));
    CHECK(contains(computers[1].client.data, {0x0F, 0, 0, 0, 7, 0, 0, 0}));  // The earlier session.
}

TEST_CASE("An RDP session gives the routing data to the same address") {
    const Bytes token{'C', 'o', 'o', 'k', 'i', 'e', ':', ' ', 'm', 's', 't', 's', '=', '1', '\r', '\n'};
    std::vector<Computer> computers(2);
    computers[0].data = redirectData(redirect(kToken, {token}));
    computers[1].data = pictureData();
    Group group;
    CHECK(group.play(computers).reason == EndReason::ServerClosed);
    CHECK(group.addresses == std::vector<Endpoint>{{"first", 3390}, {"first", 3390}});
    const Bytes& request = computers[1].client.request;
    REQUIRE(request.size() == 19 + token.size());
    CHECK(request[4] == 14 + token.size());
    CHECK(contains(request, token));
    CHECK(samePicture(group.viewer.picture, textScreen(kSize)));
}

TEST_CASE("An RDP session signs in with the sealed password of the first server") {
    for (const bool correct : {true, false}) {
        CAPTURE(correct);
        std::vector<Computer> computers(2);
        const Bytes guid = wide("AAECAwQFBgcICQoLDA0ODw==");
        const Bytes password{1, 2, 3, 4, 5};
        computers[0].data = redirectData(
            redirect(kToken | kUser | kDomain | kPassword | kSealed | kGuid | kCertificate,
                     {Bytes{'x', '\r', '\n'}, wide("sam"), wide("TEST"), password, guid,
                      containerOf(computers[correct ? 1 : 0].credentials)}));
        computers[1].method = 4;
        PduWriter data;
        data.le16(1).le16(1).le16(1).le16(1);
        data.le16(1).le16(4).le16(1).le32(0).add(pictureData());
        computers[1].data.assign(data.data().begin(), data.data().end());
        Group group;
        const SessionResult result = group.play(computers);
        // The first server knows the certificate, thus there is no question to the user.
        CHECK(group.viewer.identities.size() == 1);
        CHECK(group.viewer.questions == 1);
        if (!correct) {
            CHECK(result.reason == EndReason::EncryptionFailed);
            CHECK(computers[1].client.data.empty());
            continue;
        }
        CHECK(result.reason == EndReason::ServerClosed);
        CHECK(computers[1].client.request.back() == 0);
        CHECK(contains(computers[1].client.request, {1, 0, 8, 0, 5, 0, 0, 0}));
        PduWriter expected;
        expected.le16(1).le16(2).le16(1);
        for (const Bytes& text : {guid, wide("sam"), wide("TEST"), password}) {
            expected.le16(static_cast<std::uint32_t>(text.size())).add(text);
        }
        const Bytes& sent = computers[1].client.data;
        REQUIRE(sent.size() > expected.size());
        CHECK(std::equal(expected.data().begin(), expected.data().end(), sent.begin()));
        CHECK(samePicture(group.viewer.picture, textScreen(kSize)));
    }
}

TEST_CASE("An RDP session tells why the destination refused the password") {
    std::vector<Computer> computers(2);
    computers[0].data = redirectData(redirect(kPassword | kSealed, {Bytes{1, 2, 3}}));
    computers[1].method = 4;
    PduWriter data;
    data.le16(1).le16(1).le16(1).le16(1).le16(1).le16(4).le16(1).le32(0x775);
    computers[1].data.assign(data.data().begin(), data.data().end());
    Group group;
    const SessionResult result = group.play(computers);
    CHECK(result.reason == EndReason::AuthenticationFailed);
    CHECK(result.message == "The account is locked.");
}

TEST_CASE("An RDP session stops if the servers always send it away") {
    std::vector<Computer> computers(6);
    for (Computer& computer : computers) {
        computer.data = redirectData(redirect(kAddress, {wide("next")}));
    }
    Group group;
    CHECK(group.play(computers).reason == EndReason::Unsupported);
    CHECK(group.addresses.size() == 6);
}

TEST_CASE("An RDP session with one connection cannot use a different computer") {
    Viewer viewer;
    PlainRdpSession session(
        std::make_unique<ReplayStream>(redirectData(redirect(kAddress, {wide("next")}))), viewer);
    CHECK(session.run().reason == EndReason::Unsupported);
}
