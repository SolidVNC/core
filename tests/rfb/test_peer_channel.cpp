// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <span>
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

    void onRecordingChanged(bool on) override { recording.push_back(on); }
    void onNetworkCards(const std::vector<NetworkCard>& list) override { cards.push_back(list); }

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
    std::vector<bool> recording;
    std::vector<std::vector<NetworkCard>> cards;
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
    std::vector<std::int16_t> piece(11025 / 50 * 2);  // 20 ms without compression.
    for (std::size_t i = 0; i < piece.size(); ++i) piece[i] = static_cast<std::int16_t>(i * 999);
    const SoundFormat format{11025, 2};
    CHECK_FALSE(server.channel.sendSound(format, piece));  // Not in use.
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

    SUBCASE("The client gets the samples and the format") {
        CHECK(server.channel.sendSound(format, std::span(piece).first(100)));
        CHECK_FALSE(server.channel.hasOutput());  // The piece is not complete.
        CHECK(server.channel.sendSound(format, std::span(piece).subspan(100)));
        const Bytes first = server.next();
        CHECK(first == Bytes{1, 0, 2, 0, 0, 0x2B, 0x11});
        client.read(kSound, W().bytes(first));
        CHECK(move(server, client, kSound) == 1);
        CHECK(client.sound == piece);
        CHECK(server.channel.sendSound(format, piece));
        CHECK(server.channel.sendSound(format, std::span(piece).first(2)));
        // The format changes, and the incomplete piece goes.
        CHECK(server.channel.sendSound({22050, 1}, piece));
        CHECK(server.channel.sendSound({22050, 1}, piece));
        CHECK(move(server, client, kSound) == 3);
        CHECK(client.formats == std::vector<SoundFormat>{format, format, {22050, 1}});
    }
    SUBCASE("Old sound goes if the network is too slow") {
        std::vector<std::int16_t> second(44100 * 2);
        for (std::size_t i = 0; i < second.size(); ++i) second[i] = static_cast<std::int16_t>(i);
        CHECK(server.channel.sendSound({44100, 2}, second));
        CHECK(move(server, client, kSound) == 11);  // The format, and 10 pieces of 20 ms.
        CHECK(client.sound == std::vector<std::int16_t>(second.end() - 44100 * 2 / 5, second.end()));
    }
    SUBCASE("Opus needs less data, and the sound is almost the same") {
        for (const int rate : {8000, 12000, 16000, 24000, 48000}) {
            CAPTURE(rate);
            client.sound.clear();
            const auto samples = static_cast<std::size_t>(rate);
            std::vector<std::int16_t> tone(samples);
            for (std::size_t i = 0; i < samples; ++i) {
                tone[i] = static_cast<std::int16_t>(
                    10000 * std::sin(2 * 3.14159265 * 440 * static_cast<double>(i) / rate));
            }
            std::size_t bytes = 0;
            const std::size_t step = samples / 100;
            for (std::size_t i = 0; i < samples; i += step) {
                CHECK(server.channel.sendSound({rate, 1}, std::span(tone).subspan(i, step)));
                for (Bytes data = server.next(); !data.empty(); data = server.next()) {
                    bytes += data.size();
                    client.read(kSound, W().bytes(data));
                }
            }
            CHECK(client.formats.back() == SoundFormat{rate, 1});
            CHECK(client.sound.size() == samples);
            CHECK(bytes < 10000);
            // The codec has a delay of some milliseconds. Compare 44 waves, with
            // whole numbers, because an old processor has no fast alternative.
            double best = 0;
            for (std::size_t delay = 0; delay < samples / 50; ++delay) {
                std::int64_t product = 0, a = 0, b = 0;
                for (std::size_t i = samples - samples / 10; i < samples; ++i) {
                    const std::int32_t x = tone[i - delay], y = client.sound[i];
                    product += x * y;
                    a += x * x;
                    b += y * y;
                }
                best = std::max(best, static_cast<double>(product) /
                                          std::sqrt(static_cast<double>(a) * static_cast<double>(b)));
            }
            CHECK(best > 0.98);
        }
    }
    SUBCASE("Sound that is not correct") {
        CHECK_FALSE(server.channel.sendSound(format, std::span(piece).first(3)));
        CHECK_FALSE(server.channel.sendSound(format, {}));
        CHECK_FALSE(server.channel.sendSound({7999, 2}, piece));
        CHECK_FALSE(server.channel.sendSound({192001, 2}, piece));
        CHECK_FALSE(server.channel.sendSound({8000, 3}, std::span(piece).first(3)));
        CHECK_FALSE(client.channel.sendSound(format, piece));
        CHECK_FALSE(server.channel.hasOutput());
        client.read(kSound, W().u8(2).u16(5));  // The client ignores sound without a format.
        const auto fails = [&](const ByteWriter& data) {
            CHECK_THROWS_AS(client.read(kSound, data), ProtocolError);
        };
        fails(W().u8(1).u8(0).u8(2).pad(3));
        fails(W().u8(1).u8(0).u8(3).u32(8000));
        fails(W().u8(1).u8(0).u8(2).u32(0xFFFFFFFF));
        client.read(kSound, W().u8(1).u8(0).u8(2).u32(8000));
        fails(W().u8(2).u16(5));
        fails(W().u8(2));
        client.read(kSound, W().u8(1).u8(1).u8(2).u32(48000));
        fails(W().u8(2).u8(0xFF));
        // The client ignores a method and a format that only a newer server can have.
        for (const std::uint8_t method : Bytes{99, 1}) {
            client.read(kSound, W().u8(1).u8(method).u8(2).u32(44100));
            client.read(kSound, W().u8(2).u8(5));
        }
        server.read(kSound, W().u8(1).u8(0).u8(2).u32(0));  // Only the server sends sound.
        CHECK(client.formats.empty());
    }
    SUBCASE("The end of the permission removes the sound that waits") {
        CHECK(server.channel.sendSound(format, piece));
        CHECK(server.next().front() == 1);
        server.channel.permit(Feature::None);
        CHECK(server.next().size() == 5);  // Only the new permission.
        CHECK_FALSE(server.channel.hasOutput());
        server.channel.permit(Feature::Sound);
        CHECK(server.next().size() == 5);
        CHECK(server.channel.sendSound(format, piece));
        CHECK(server.next().front() == 1);  // The format comes again.
    }
}

TEST_CASE("Each side tells the other side about a recording") {
    Side server(PeerSide::Server, Feature::Recording);
    Side client(PeerSide::Client, Feature::Recording);
    const auto move = [](Side& from, Side& to) {
        for (Bytes data = from.next(); !data.empty(); data = from.next()) {
            to.read(0, W().bytes(data));
        }
    };
    SUBCASE("A recording that is older than the connection") {
        CHECK(server.channel.announceRecording(true) == RecordingNotice::CannotTell);
        server.channel.start();
        move(server, client);
        CHECK(client.recording == std::vector{true});
        CHECK(server.channel.announceRecording(true) == RecordingNotice::Told);
        CHECK_FALSE(server.channel.hasOutput());
    }
    SUBCASE("The client needs a permission") {
        server.channel.start();
        move(server, client);
        move(client, server);
        CHECK(client.channel.announceRecording(true) == RecordingNotice::Told);
        move(client, server);
        server.channel.permit(Feature::None);
        move(server, client);
        CHECK(client.changes == 2);
        CHECK(client.channel.announceRecording(false) == RecordingNotice::Told);
        move(client, server);
        CHECK(server.recording == std::vector{true, false});
        CHECK(client.channel.announceRecording(true) == RecordingNotice::NotPermitted);
        CHECK_FALSE(client.channel.hasOutput());
        CHECK(server.channel.announceRecording(true) == RecordingNotice::Told);
    }
    SUBCASE("A message without its value") {
        CHECK_THROWS_AS(client.read(0, W().u8(2)), ProtocolError);
    }
}

TEST_CASE("The server tells the client how to start the computer") {
    Side server(PeerSide::Server, Feature::None);
    Side client(PeerSide::Client, Feature::None);
    std::vector<NetworkCard> cards{{{1, 2, 3, 4, 5, 6}, {10, 0, 0, 255}}, {{7, 8, 9, 10, 11, 12}, {192, 168, 1, 255}}};
    server.channel.setNetworkCards(cards);
    CHECK_FALSE(server.channel.hasOutput());
    server.channel.start();
    server.next();  // The features.
    const Bytes message = server.next();
    CHECK(message == Bytes{3, 2, 1, 2, 3, 4, 5, 6, 10, 0, 0, 255, 7, 8, 9, 10, 11, 12, 192, 168, 1, 255});
    client.read(0, W().bytes(message));
    REQUIRE(client.cards.size() == 1);
    CHECK(client.cards.front() == cards);
    server.read(0, W().bytes(message));
    CHECK(server.cards.empty());  // A client cannot tell cards.

    server.channel.setNetworkCards(cards);
    CHECK_FALSE(server.channel.hasOutput());
    cards.resize(100);
    server.channel.setNetworkCards(cards);
    client.read(0, W().bytes(server.next()));
    CHECK(client.cards.back().size() == kMaxNetworkCards);
    server.channel.setNetworkCards({});
    client.read(0, W().bytes(server.next()));
    CHECK(client.cards.back().empty());
    CHECK_THROWS_AS(client.read(0, W().u8(3)), ProtocolError);
    CHECK_THROWS_AS(client.read(0, W().u8(3).u8(2).bytes(Bytes(19))), ProtocolError);
}
