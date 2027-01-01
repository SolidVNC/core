// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>
#include <freerdp/codec/audio.h>

#include <cstdint>
#include <vector>

#include "sound.h"

using namespace solidvnc;
using namespace solidvnc::rdp;

namespace {

rdpsndDevicePlugin* registered = nullptr;  ///< The device that FreeRDP would use.

/** A sound device with a log of its samples. */
class TestSound {
public:
    TestSound() {
        FREERDP_RDPSND_DEVICE_ENTRY_POINTS channel{};
        channel.pRegisterRdpsndDevice = [](rdpsndPlugin*, rdpsndDevicePlugin* newDevice) {
            registered = newDevice;
        };
        REQUIRE(sound_.attach(channel) == 0);
        device = registered;
    }
    ~TestSound() { device->Free(device); }

    /**
     * Play some bytes.
     * @param data  The bytes.
     */
    void play(const std::vector<BYTE>& data) { device->Play(device, data.data(), data.size()); }

    rdpsndDevicePlugin* device;
    SoundFormat format;
    std::vector<std::int16_t> samples;

private:
    Sound sound_{[this](const SoundFormat& newFormat, std::span<const std::int16_t> data) {
        format = newFormat;
        samples.insert(samples.end(), data.begin(), data.end());
    }};
};

/**
 * Make a format.
 * @param tag       The type of the data.
 * @param channels  The number of channels.
 * @param rate      The samples in each second.
 * @param bits      The bits of a sample.
 */
AUDIO_FORMAT makeFormat(UINT16 tag, UINT16 channels, UINT32 rate, UINT16 bits) {
    AUDIO_FORMAT format{};
    format.wFormatTag = tag;
    format.nChannels = channels;
    format.nSamplesPerSec = rate;
    format.wBitsPerSample = bits;
    return format;
}

}  // namespace

TEST_CASE("The sound device gives the samples and the format") {
    TestSound sound;
    const AUDIO_FORMAT stereo = makeFormat(WAVE_FORMAT_PCM, 2, 48000, 16);
    REQUIRE(sound.device->Open(sound.device, &stereo, 0));
    sound.play({0x01, 0x00, 0xFF, 0xFF, 0x00, 0x80, 0xFF, 0x7F, 0x55});
    CHECK(sound.format == SoundFormat{48000, 2});
    // The last byte is not a full sample.
    CHECK(sound.samples == std::vector<std::int16_t>{1, -1, -32768, 32767});
}

TEST_CASE("The sound device uses the volume of each channel") {
    TestSound sound;
    const AUDIO_FORMAT stereo = makeFormat(WAVE_FORMAT_PCM, 2, 44100, 16);
    REQUIRE(sound.device->Open(sound.device, &stereo, 0));
    CHECK(sound.device->GetVolume(sound.device) == 0xFFFFFFFF);
    REQUIRE(sound.device->SetVolume(sound.device, 0x0000FFFF));  // Only the left channel.
    sound.play({0x00, 0x80, 0x00, 0x80});
    CHECK(sound.samples == std::vector<std::int16_t>{-32768, 0});
}

TEST_CASE("The sound device accepts only formats that it can give to the listener") {
    TestSound sound;
    const auto accepts = [&](AUDIO_FORMAT format) {
        return sound.device->FormatSupported(sound.device, &format) &&
               sound.device->Open(sound.device, &format, 0);
    };
    CHECK(accepts(makeFormat(WAVE_FORMAT_PCM, 1, 8000, 16)));
    CHECK_FALSE(accepts(makeFormat(WAVE_FORMAT_PCM, 2, 44100, 8)));
    CHECK_FALSE(accepts(makeFormat(WAVE_FORMAT_PCM, 0, 44100, 16)));
    CHECK_FALSE(accepts(makeFormat(WAVE_FORMAT_PCM, 6, 44100, 16)));
    CHECK_FALSE(accepts(makeFormat(WAVE_FORMAT_PCM, 2, 0, 16)));
    const AUDIO_FORMAT compressed = makeFormat(WAVE_FORMAT_DVI_ADPCM, 2, 22050, 4);
    CHECK_FALSE(accepts(compressed));

    // FreeRDP decompresses the other formats to this format.
    AUDIO_FORMAT format{};
    REQUIRE(sound.device->DefaultFormat(sound.device, &compressed, &format));
    CHECK(accepts(format));
    CHECK(format.nAvgBytesPerSec == 22050 * 4);
}
