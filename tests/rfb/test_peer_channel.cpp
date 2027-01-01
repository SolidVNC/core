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

    void onSound(const SoundFormat& format, std::span<const std::int16_t> samples) override {
        formats.push_back(format);
        sound.insert(sound.end(), samples.begin(), samples.end());
    }

    /**
     * Make a side.
     * @param side       The side.
     * @param permitted  The features that it permits.
     */
    explicit Side(PeerSide side = PeerSide::Server,
                  Feature permitted = Feature::Chat | Feature::Clipboard)
        : channel(side, permitted, *this, [] {}) {}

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
    std::vector<SoundFormat> formats;
    std::vector<std::int16_t> sound;
    PeerChannel channel;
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

TEST_CASE("The server sends sound in small pieces") {
    constexpr std::uint8_t kSound = 3;
    Side server(PeerSide::Server, Feature::Sound);
    Side client(PeerSide::Client, Feature::Sound);
    const std::vector<std::int16_t> samples{1, -1, 0x1234, -32768};
    CHECK_FALSE(server.channel.sendSound({8000, 2}, samples));  // Not in use.
    const auto move = [&](Side& from, Side& to, std::uint8_t part) {
        int count = 0;
        for (Bytes data = from.next(); !data.empty(); data = from.next(), ++count) {
            to.read(part, W().bytes(data));
        }
        return count;
    };
    server.channel.start();
    move(server, client, 0);
    move(client, server, 0);

    REQUIRE(server.channel.sendSound({8000, 2}, samples));
    CHECK(server.next() == Bytes{1, 0, 2, 0, 0, 0x1F, 0x40});
    CHECK(server.next() == Bytes{2, 1, 0, 0xFF, 0xFF, 0x34, 0x12, 0, 0x80});
    CHECK(server.channel.sendSound({8000, 2}, samples));
    CHECK(server.next().front() == 2);  // The client knows the format.

    SUBCASE("The client gets the samples and the format") {
        CHECK(server.channel.sendSound({48000, 1}, samples));
        CHECK(server.channel.sendSound({44100, 2}, samples));
        CHECK(move(server, client, kSound) == 4);
        CHECK(client.formats == std::vector<SoundFormat>{{48000, 1}, {44100, 2}});
        CHECK(client.sound == std::vector<std::int16_t>{1, -1, 0x1234, -32768, 1, -1, 0x1234, -32768});
    }
    SUBCASE("Old sound goes if the network is too slow") {
        std::vector<std::int16_t> second(44100 * 2);
        for (std::size_t i = 0; i < second.size(); ++i) second[i] = static_cast<std::int16_t>(i);
        CHECK(server.channel.sendSound({44100, 2}, second));
        CHECK(move(server, client, kSound) == 11);  // The format, and 10 pieces of 20 ms.
        CHECK(client.sound == std::vector<std::int16_t>(second.end() - 44100 * 2 / 5, second.end()));
    }
    SUBCASE("Sound that is not correct") {
        CHECK_FALSE(server.channel.sendSound({8000, 2}, std::span(samples).first(3)));
        CHECK_FALSE(server.channel.sendSound({8000, 2}, {}));
        CHECK_FALSE(server.channel.sendSound({7999, 2}, samples));
        CHECK_FALSE(server.channel.sendSound({192001, 2}, samples));
        CHECK_FALSE(server.channel.sendSound({8000, 3}, samples));
        CHECK_FALSE(client.channel.sendSound({8000, 2}, samples));
        CHECK_FALSE(server.channel.hasOutput());
        client.read(kSound, W().u8(2).u16(5));  // The client ignores sound without a format.
        CHECK_THROWS_AS(client.read(kSound, W().u8(1).u8(0).u8(2).pad(3)), ProtocolError);
        CHECK_THROWS_AS(client.read(kSound, W().u8(1).u8(0).u8(3).u32(8000)), ProtocolError);
        CHECK_THROWS_AS(client.read(kSound, W().u8(1).u8(0).u8(2).u32(0xFFFFFFFF)), ProtocolError);
        client.read(kSound, W().u8(1).u8(0).u8(2).u32(8000));
        CHECK_THROWS_AS(client.read(kSound, W().u8(2).u16(5)), ProtocolError);
        CHECK_THROWS_AS(client.read(kSound, W().u8(2)), ProtocolError);
        client.read(kSound, W().u8(1).u8(99).u8(2).u32(8000));  // A method of a newer server.
        client.read(kSound, W().u8(2).u8(5));
        server.read(kSound, W().u8(1).u8(0).u8(2).u32(0));  // Only the server sends sound.
        CHECK(client.formats.empty());
    }
    SUBCASE("The end of the permission removes the sound that waits") {
        CHECK(server.channel.sendSound({8000, 2}, samples));
        server.channel.permit(Feature::None);
        CHECK(server.next().size() == 5);  // Only the new permission.
        CHECK_FALSE(server.channel.hasOutput());
        server.channel.permit(Feature::Sound);
        CHECK(server.next().size() == 5);
        CHECK(server.channel.sendSound({8000, 2}, samples));
        CHECK(server.next().front() == 1);  // The format comes again.
    }
}
