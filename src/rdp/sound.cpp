// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "sound.h"

#include <freerdp/channels/wtsvc.h>
#include <freerdp/codec/audio.h>

#include <cstring>
#include <new>

namespace solidvnc::rdp {
namespace {

constexpr UINT16 kSampleBits = 16;
constexpr UINT32 kMinRate = 4000;
constexpr UINT32 kMaxRate = 192000;
constexpr UINT32 kFullVolume = 0xFFFF;

/**
 * Tell if the rate and the channels of a format are usual.
 * @param format  The format.
 */
bool isUsual(const AUDIO_FORMAT& format) {
    return (format.nChannels == 1 || format.nChannels == 2) &&
           format.nSamplesPerSec >= kMinRate && format.nSamplesPerSec <= kMaxRate;
}

}  // namespace

UINT Sound::attach(const FREERDP_RDPSND_DEVICE_ENTRY_POINTS& channel) noexcept {
    auto* const device = new (std::nothrow) Device{};
    if (device == nullptr) return CHANNEL_RC_NO_MEMORY;
    device->sound = this;
    device->base.FormatSupported = onFormatSupported;
    device->base.DefaultFormat = onDefaultFormat;
    device->base.Open = onOpen;
    device->base.GetVolume = onGetVolume;
    device->base.SetVolume = onSetVolume;
    device->base.Play = onPlay;
    device->base.Free = onFree;
    channel.pRegisterRdpsndDevice(channel.rdpsnd, &device->base);
    return CHANNEL_RC_OK;
}

void Sound::onFree(rdpsndDevicePlugin* device) { delete reinterpret_cast<Device*>(device); }

BOOL Sound::onFormatSupported(rdpsndDevicePlugin*, const AUDIO_FORMAT* format) {
    return format->wFormatTag == WAVE_FORMAT_PCM && format->wBitsPerSample == kSampleBits &&
           isUsual(*format);
}

BOOL Sound::onDefaultFormat(rdpsndDevicePlugin*, const AUDIO_FORMAT* wanted,
                            AUDIO_FORMAT* format) {
    // FreeRDP decompresses the other formats to this one.
    format->wFormatTag = WAVE_FORMAT_PCM;
    format->nChannels = wanted->nChannels;
    format->nSamplesPerSec = wanted->nSamplesPerSec;
    format->wBitsPerSample = kSampleBits;
    format->nBlockAlign = static_cast<UINT16>(wanted->nChannels * kSampleBits / 8);
    format->nAvgBytesPerSec = wanted->nSamplesPerSec * format->nBlockAlign;
    format->cbSize = 0;
    return TRUE;
}

BOOL Sound::onOpen(rdpsndDevicePlugin* device, const AUDIO_FORMAT* format, UINT32) {
    if (!onFormatSupported(device, format)) return FALSE;
    of(device).format_ = {static_cast<int>(format->nSamplesPerSec), format->nChannels};
    return TRUE;
}

UINT32 Sound::onGetVolume(rdpsndDevicePlugin* device) { return of(device).volume_; }

BOOL Sound::onSetVolume(rdpsndDevicePlugin* device, UINT32 volume) {
    of(device).volume_ = volume;
    return TRUE;
}

UINT Sound::onPlay(rdpsndDevicePlugin* device, const BYTE* data, size_t size) {
    try {
        of(device).play(data, size);
    } catch (const std::bad_alloc&) {
        // The session continues without this part of the sound.
    }
    return 0;  // The additional delay of this device.
}

void Sound::play(const BYTE* data, std::size_t size) {
    const auto channels = static_cast<std::size_t>(format_.channels);
    const std::size_t frames = size / (channels * sizeof(std::int16_t));
    if (frames == 0) return;
    // The data is little-endian, as the processors of all our systems. It can
    // have an address that is not correct for 16-bit values.
    samples_.resize(frames * channels);
    std::memcpy(samples_.data(), data, samples_.size() * sizeof(std::int16_t));
    if (volume_ != 0xFFFFFFFF) {
        for (std::size_t i = 0; i < samples_.size(); ++i) {
            const UINT32 volume = i % channels == 0 ? volume_ & kFullVolume : volume_ >> 16;
            samples_[i] = static_cast<std::int16_t>(
                std::int64_t{samples_[i]} * volume / kFullVolume);
        }
    }
    receiver_(format_, samples_);
}

}  // namespace solidvnc::rdp
