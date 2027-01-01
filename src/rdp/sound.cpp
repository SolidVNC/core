// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "sound.h"

#include <freerdp/channels/wtsvc.h>
#include <freerdp/codec/audio.h>

#include <new>

namespace solidvnc::rdp {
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
    return isPlayable(format->wFormatTag, format->nChannels, format->nSamplesPerSec,
                      format->wBitsPerSample);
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

UINT32 Sound::onGetVolume(rdpsndDevicePlugin* device) { return of(device).samples_.volume(); }

BOOL Sound::onSetVolume(rdpsndDevicePlugin* device, UINT32 volume) {
    of(device).samples_.setVolume(volume);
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
    const std::span<const std::int16_t> samples = samples_.read({data, size}, format_.channels);
    if (!samples.empty()) receiver_(format_, samples);
}

}  // namespace solidvnc::rdp
