// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "peer_channel.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/recording.h"

using namespace solidvnc;
using namespace solidvnc::rfb;

namespace {

/** A server side of the channel with a log of its events. */
class Side : public PeerListener {
public:
    void onFeaturesChanged() override { ++changes; }
    void onChat(const std::string& text, const std::string& sender) override {
        chat.push_back(sender + ": " + text);
    }

    /**
     * Read one message.
     * @param part  The part of the channel.
     * @param data  The data.
     */
    void read(std::uint8_t part, const ByteWriter& data) {
        ByteWriter message;
        message.u8(part).u16(static_cast<std::uint16_t>(data.size())).bytes(data.data());
        ReplayStream stream({message.data().begin(), message.data().end()});
        ByteReader reader(stream);
        channel.read(reader);
        CHECK_THROWS_AS(reader.u8(), ServerClosedError);  // All of the data was used.
    }

    /** Get the data of the next message to send, without its header. */
    std::vector<std::uint8_t> next() {
        ByteWriter message;
        if (!channel.take(message)) return {};
        return {message.data().begin() + 4, message.data().end()};
    }

    int changes = 0;
    std::vector<std::string> chat;
    PeerChannel channel{PeerSide::Server, Feature::Chat | Feature::Clipboard, *this, [] {}};
};

using Bytes = std::vector<std::uint8_t>;
using W = ByteWriter;

}  // namespace

TEST_CASE("The channel starts with the features of the two sides") {
    Side side;
    CHECK_FALSE(side.channel.hasOutput());
    side.channel.start();
    side.channel.start();
    CHECK(side.next() == Bytes{1, 0, 0, 0, 1});
    CHECK_FALSE(side.channel.hasOutput());
    CHECK(side.channel.features() == Feature::None);
    CHECK_FALSE(side.channel.sendChat("too early", {}));
    // The other side can have features that this version does not know.
    side.read(0, W().u8(1).u32(0xFFFFFFFF).text("more"));
    CHECK(side.channel.features() == Feature::Chat);
    side.read(0, W().u8(1).u32(0xFFFFFFFF));
    CHECK(side.changes == 1);
    CHECK_FALSE(side.channel.hasOutput());
}

TEST_CASE("The channel ignores what it does not know or permit") {
    Side side;
    const W chat = W().u8(1).u8(3).text("Kimtext");
    side.read(1, chat);  // Chat is not in use.
    CHECK(side.chat.empty());
    side.read(0, W().u8(1).u32(1));
    side.read(1, chat);
    CHECK(side.chat == std::vector<std::string>{": text"});  // A client cannot give a name.
    side.read(0, W());
    side.read(0, W().u8(77).u8(1));
    side.read(1, W().u8(77).u8(1));
    side.read(99, chat);
    CHECK(side.chat.size() == 1);
    side.channel.permit(Feature::None);
    side.read(1, chat);
    CHECK(side.chat.size() == 1);
}

TEST_CASE("The channel refuses messages that are too short") {
    Side side;
    CHECK_THROWS_AS(side.read(0, W().u8(1).u16(1)), ProtocolError);
    side.read(0, W().u8(1).u32(1));
    CHECK_THROWS_AS(side.read(1, W().u8(1)), ProtocolError);
    CHECK_THROWS_AS(side.read(1, W().u8(1).u8(0)), ProtocolError);
    CHECK_THROWS_AS(side.read(1, W().u8(1).u8(3).text("Kim")), ProtocolError);
}
