// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <memory>
#include <span>

#include "rdp_server.h"
#include "samples.h"
#include "solidvnc/base/recording.h"

using namespace solidvnc;
using namespace solidvnc::test;
using namespace solidvnc::rdp;

namespace {

/** Keeps the sound of a session. */
class Viewer final : public SessionListener {
public:
    void onSound(const SoundFormat& format, std::span<const std::int16_t> samples) override {
        formats.push_back(format);
        sound.insert(sound.end(), samples.begin(), samples.end());
    }

    std::vector<SoundFormat> formats;
    std::vector<std::int16_t> sound;
};

/** The result of a session with sound. */
struct Result {
    Viewer viewer;
    EndReason reason = EndReason::InternalError;
    std::vector<Bytes> answers;  ///< The messages of the client.
};

/**
 * Operate a session with sound.
 * @param messages  The messages of the server on the channel of the sound.
 */
std::unique_ptr<Result> play(const std::vector<PduWriter>& messages) {
    RdpServer server({10, 10}, 32, true);
    for (const PduWriter& message : messages) server.sendVirtual(kRdpSound, message.data());
    auto stream = std::make_unique<ReplayStream>(server.data());
    const ReplayStream& replay = *stream;
    ClientOptions options;
    options.sound = true;
    auto result = std::make_unique<Result>();
    PlainRdpSession session(std::move(stream), result->viewer, options);
    result->reason = session.run().reason;
    result->answers = virtualMessages(replay.written(), kRdpSound);
    return result;
}

/**
 * Add the description of a format.
 * @param out       The destination.
 * @param type      The number of the format.
 * @param channels  The number of channels.
 * @param rate      The samples in each second.
 * @param bits      The bits of a sample.
 * @param more      The number of bytes after the description.
 */
void addFormat(PduWriter& out, std::uint32_t type, std::uint32_t channels, std::uint32_t rate,
               std::uint32_t bits, std::uint32_t more = 0) {
    out.le16(type).le16(channels).le32(rate).le32(rate * channels * bits / 8);
    out.le16(channels * bits / 8).le16(bits).le16(more).zeros(more);
}

/**
 * Make a message.
 * @param type      The type.
 * @param contents  The contents.
 */
PduWriter makeMessage(std::uint8_t type, const PduWriter& contents) {
    PduWriter out;
    out.add({type, 0}).le16(static_cast<std::uint32_t>(contents.size())).add(contents.data());
    return out;
}

/** Make the list of a server: a compressed format, and two formats without compression. */
PduWriter makeFormats() {
    PduWriter list;
    list.zeros(14).le16(3).add({0xFF}).le16(8).zeros(1);
    addFormat(list, 0x11, 2, 22050, 4, 2);
    addFormat(list, 1, 2, 44100, 16);
    addFormat(list, 1, 1, 8000, 16);
    return makeMessage(7, list);
}

}  // namespace

TEST_CASE("An RDP client selects the sound formats that it can play") {
    const auto result = play({makeFormats(), makeMessage(6, PduWriter().le16(99).le16(0))});
    CHECK(result->reason == EndReason::ServerClosed);
    PduWriter expected;
    expected.le32(3).le32(0xFFFFFFFF).le32(0).le16(0).le16(2).zeros(1).le16(6).zeros(1);
    addFormat(expected, 1, 2, 44100, 16);
    addFormat(expected, 1, 1, 8000, 16);
    REQUIRE(result->answers.size() == 3);
    const auto same = [&](std::size_t i, const PduWriter& message) {
        return std::equal(result->answers[i].begin(), result->answers[i].end(),
                          message.data().begin(), message.data().end());
    };
    CHECK(same(0, makeMessage(7, expected)));
    CHECK(same(1, makeMessage(12, PduWriter().le16(2).le16(0))));
    CHECK(same(2, makeMessage(6, PduWriter().le16(99).le16(0))));
}

TEST_CASE("An RDP client plays the two types of sound blocks and confirms them") {
    const PduWriter info = PduWriter().le16(1000).le16(0).add({7, 0, 0, 0}).le16(1).le16(2);
    const PduWriter full =
        PduWriter().le16(1001).le16(1).add({8, 0, 0, 0}).le32(5).le16(5).le16(0xFFFF);
    const auto result = play({makeFormats(), makeMessage(2, info),
                              PduWriter().zeros(4).le16(3).le16(4), makeMessage(13, full)});
    CHECK(result->reason == EndReason::ServerClosed);
    CHECK(result->viewer.formats == std::vector{SoundFormat{44100, 2}, SoundFormat{8000, 1}});
    CHECK(result->viewer.sound == std::vector<std::int16_t>{1, 2, 3, 4, 5, -1});
    REQUIRE(result->answers.size() == 4);
    CHECK(result->answers[2] == Bytes{5, 0, 4, 0, 0xE8, 3, 7, 0});
    CHECK(result->answers[3] == Bytes{5, 0, 4, 0, 0xE9, 3, 8, 0});
}

TEST_CASE("An RDP client plays the sound of a dynamic channel") {
    RdpServer server({10, 10}, 32, true);
    /** Send a message on the dynamic channel 5. */
    const auto send = [&](std::uint8_t command, ByteView contents) {
        server.sendVirtual(kRdpDynamic, PduWriter().add({command, 5}).add(contents).data());
    };
    PduWriter name;
    name.text("AUDIO_PLAYBACK_DVC").u8(0);
    send(0x10, name.data());
    send(0x30, makeFormats().data());
    send(0x30, makeMessage(13, PduWriter().le16(1).le16(1).add({9, 0, 0, 0}).le32(5).le16(77)).data());
    auto stream = std::make_unique<ReplayStream>(server.data());
    const ReplayStream& replay = *stream;
    ClientOptions options;
    options.sound = true;
    Viewer viewer;
    PlainRdpSession session(std::move(stream), viewer, options);
    CHECK(session.run().reason == EndReason::ServerClosed);
    CHECK(viewer.sound == std::vector<std::int16_t>{77});
    const std::vector<Bytes> answers = virtualMessages(replay.written(), kRdpDynamic);
    REQUIRE(answers.size() == 4);
    CHECK(answers[0] == Bytes{0x12, 5, 0, 0, 0, 0, 0, 0, 0});
    CHECK(answers[3] == Bytes{0x32, 5, 0, 0, 0, 5, 0, 4, 0, 1, 0, 9, 0});
}

TEST_CASE("An RDP client uses the volume of each sound channel") {
    SampleReader reader;
    const Bytes data{0x00, 0x80, 0x00, 0x80, 0x55};
    const auto read = [&] {
        const std::span<const std::int16_t> samples = reader.read(data, 2);
        return std::vector<std::int16_t>(samples.begin(), samples.end());
    };
    // The last byte is not a full sample.
    CHECK(read() == std::vector<std::int16_t>{-32768, -32768});
    reader.setVolume(0x0000FFFF);  // Only the left channel.
    CHECK(read() == std::vector<std::int16_t>{-32768, 0});
}

TEST_CASE("An RDP client refuses a sound format that it did not select") {
    const PduWriter block = PduWriter().le16(0).le16(2).add({1, 0, 0, 0}).le32(0).le32(0);
    CHECK(play({makeFormats(), makeMessage(13, block)})->reason == EndReason::ProtocolError);
    CHECK(play({makeMessage(13, block)})->reason == EndReason::ProtocolError);
}
