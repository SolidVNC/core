// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <freerdp/client/rdpsnd.h>

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include "solidvnc/base/sound.h"

namespace solidvnc::rdp {

/**
 * The sound channel of a session. FreeRDP uses the object as a sound device.
 *
 * FreeRDP decompresses the sound, and the object gives the samples to a
 * receiver. Use all functions in the thread of the session.
 */
class Sound {
public:
    /** The name of this device in FreeRDP. */
    static constexpr char kDevice[] = "solidvnc";

    /** Receives the samples. It must not throw. */
    using Receiver =
        std::function<void(const SoundFormat& format, std::span<const std::int16_t> samples)>;

    /**
     * Make the sound device.
     * @param receiver  Receives the samples.
     */
    explicit Sound(Receiver receiver) : receiver_(std::move(receiver)) {}

    /**
     * Give a sound channel its device. The object must exist longer than the channel.
     * @param channel  The functions of the channel.
     * @return The result for FreeRDP.
     */
    UINT attach(const FREERDP_RDPSND_DEVICE_ENTRY_POINTS& channel) noexcept;

private:
    /** The device of FreeRDP with a link to this object. */
    struct Device {
        rdpsndDevicePlugin base;
        Sound* sound;
    };

    /**
     * Get the object of a device.
     * @param device  The device.
     */
    static Sound& of(rdpsndDevicePlugin* device) {
        return *reinterpret_cast<Device*>(device)->sound;
    }

    /**
     * Give samples to the receiver, with the volume of the server.
     * @param data  The bytes of the samples.
     * @param size  The number of bytes.
     */
    void play(const BYTE* data, std::size_t size);

    // The functions for FreeRDP. The parameters are those of FreeRDP.
    static BOOL onFormatSupported(rdpsndDevicePlugin* device, const AUDIO_FORMAT* format);
    static BOOL onDefaultFormat(rdpsndDevicePlugin* device, const AUDIO_FORMAT* wanted,
                                AUDIO_FORMAT* format);
    static BOOL onOpen(rdpsndDevicePlugin* device, const AUDIO_FORMAT* format, UINT32 latency);
    static UINT32 onGetVolume(rdpsndDevicePlugin* device);
    static BOOL onSetVolume(rdpsndDevicePlugin* device, UINT32 volume);
    static UINT onPlay(rdpsndDevicePlugin* device, const BYTE* data, size_t size);
    static void onFree(rdpsndDevicePlugin* device);

    Receiver receiver_;
    SoundFormat format_;
    UINT32 volume_ = 0xFFFFFFFF;  ///< 16 bits for the right channel, then 16 for the left.
    std::vector<std::int16_t> samples_;
};

}  // namespace solidvnc::rdp
