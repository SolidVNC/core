// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "offer.h"
#include "solidvnc/base/error.h"
#include "stun.h"

using namespace solidvnc;
using namespace solidvnc::p2p;

namespace {

const std::string kPassword = "VOkJxbRl1RmTxUk/WvJxBt";

}  // namespace

TEST_CASE("A STUN request from the examples of RFC 5769 is read") {
    const Bytes packet{
        0x00, 0x01, 0x00, 0x58, 0x21, 0x12, 0xa4, 0x42, 0xb7, 0xe7, 0xa7, 0x01, 0xbc, 0x34, 0xd6, 0x86, 0xfa, 0x87,
        0xdf, 0xae, 0x80, 0x22, 0x00, 0x10, 0x53, 0x54, 0x55, 0x4e, 0x20, 0x74, 0x65, 0x73, 0x74, 0x20, 0x63, 0x6c,
        0x69, 0x65, 0x6e, 0x74, 0x00, 0x24, 0x00, 0x04, 0x6e, 0x00, 0x01, 0xff, 0x80, 0x29, 0x00, 0x08, 0x93, 0x2f,
        0xf9, 0xb1, 0x51, 0x26, 0x3b, 0x36, 0x00, 0x06, 0x00, 0x09, 0x65, 0x76, 0x74, 0x6a, 0x3a, 0x68, 0x36, 0x76,
        0x59, 0x20, 0x20, 0x20, 0x00, 0x08, 0x00, 0x14, 0x9a, 0xea, 0xa7, 0x0c, 0xbf, 0xd8, 0xcb, 0x56, 0x78, 0x1e,
        0xf2, 0xb5, 0xb2, 0xd3, 0xf2, 0x49, 0xc1, 0xb5, 0x71, 0xa2, 0x80, 0x28, 0x00, 0x04, 0xe5, 0x7a, 0x3b, 0xcf};
    const auto message = StunMessage::parse(packet);
    REQUIRE(message.has_value());
    CHECK(message->method == StunMethod::Binding);
    CHECK(message->kind == StunClass::Request);
    CHECK(message->text(StunAttribute::UserName) == "evtj:h6vY");
    CHECK(message->number(StunAttribute::Priority) == 0x6e0001ffU);
    CHECK(message->verify(viewOf(kPassword)));
    CHECK_FALSE(message->verify(viewOf("incorrect")));

    const std::size_t checksum = packet.size() - 8;
    for (std::size_t i = 0; i < packet.size(); ++i) {
        // With a different number, the checksum is an unknown attribute, and a reader ignores it.
        if (i == checksum || i == checksum + 1) continue;
        Bytes changed = packet;
        changed[i] ^= 1;
        CHECK_FALSE(StunMessage::parse(changed).has_value());
        CHECK_FALSE(StunMessage::parse(ByteView(packet).first(i)).has_value());
    }
}

TEST_CASE("A STUN answer from the examples of RFC 5769 gives the address") {
    const Bytes packet{0x01, 0x01, 0x00, 0x3c, 0x21, 0x12, 0xa4, 0x42, 0xb7, 0xe7, 0xa7, 0x01, 0xbc, 0x34, 0xd6, 0x86,
                       0xfa, 0x87, 0xdf, 0xae, 0x80, 0x22, 0x00, 0x0b, 0x74, 0x65, 0x73, 0x74, 0x20, 0x76, 0x65, 0x63,
                       0x74, 0x6f, 0x72, 0x20, 0x00, 0x20, 0x00, 0x08, 0x00, 0x01, 0xa1, 0x47, 0xe1, 0x12, 0xa6, 0x43,
                       0x00, 0x08, 0x00, 0x14, 0x2b, 0x91, 0xf5, 0x99, 0xfd, 0x9e, 0x90, 0xc3, 0x8c, 0x74, 0x89, 0xf9,
                       0x2a, 0xf9, 0xba, 0x53, 0xf0, 0x6b, 0xe7, 0xd7, 0x80, 0x28, 0x00, 0x04, 0xc0, 0x7d, 0x4c, 0x96};
    const auto message = StunMessage::parse(packet);
    REQUIRE(message.has_value());
    CHECK(message->kind == StunClass::Success);
    CHECK(message->verify(viewOf(kPassword)));
    const auto address = message->address(StunAttribute::XorMappedAddress);
    REQUIRE(address.has_value());
    CHECK(address->port == 32853);
    CHECK(Bytes(address->bytes().begin(), address->bytes().end()) == Bytes{192, 0, 2, 1});
}

TEST_CASE("The code reads its own STUN messages") {
    Address address;
    address.isV6 = true;
    for (std::size_t i = 0; i < 16; ++i) address.ip[i] = static_cast<std::uint8_t>(i * 7);
    address.port = 4711;
    for (const StunMethod method : {StunMethod::Binding, StunMethod::Allocate, StunMethod::Refresh, StunMethod::ChannelBind}) {
        for (const StunClass kind : {StunClass::Request, StunClass::Indication, StunClass::Success, StunClass::Error}) {
            StunMessage message(method, kind, StunMessage::randomId());
            message.add(StunAttribute::Realm, "odd").addAddress(StunAttribute::PeerAddress, address);
            const auto copy = StunMessage::parse(message.encode(viewOf("key")));
            REQUIRE(copy.has_value());
            CHECK(copy->method == method);
            CHECK(copy->kind == kind);
            CHECK(copy->id == message.id);
            CHECK(copy->text(StunAttribute::Realm) == "odd");
            CHECK((copy->address(StunAttribute::PeerAddress) == address));
            CHECK(copy->verify(viewOf("key")));
        }
    }
}

TEST_CASE("The key for a TURN server agrees with the example of RFC 8489") {
    CHECK(turnKey("user", "realm", "pass") ==
          Bytes{0x84, 0x93, 0xfb, 0xc5, 0x3b, 0xa5, 0x82, 0xfb, 0x4c, 0x04, 0x4c, 0x45, 0x6b, 0xdc, 0x40, 0xeb});
}

TEST_CASE("An offer goes through its text form") {
    Offer offer = Offer::create();
    Address v6;
    v6.isV6 = true;
    v6.ip[15] = 1;
    v6.port = 65535;
    Address v4;
    v4.ip = {1, 2, 3, 4};
    offer.candidates = {{CandidateKind::Local, v6}, {CandidateKind::Relay, v4}};
    const std::string text = offer.toText();
    const Offer copy = Offer::parse(text);
    CHECK(copy.name == offer.name);
    CHECK(copy.password == offer.password);
    CHECK(copy.token == offer.token);
    CHECK((copy.candidates == offer.candidates));
    CHECK(Offer::create().password != offer.password);

    for (const std::string& incorrect : {std::string(), std::string("x"), text.substr(0, 20), text.substr(0, text.size() - 4), text + "AAAA"}) {
        CHECK_THROWS_AS(Offer::parse(incorrect), ProtocolError);
    }
}
