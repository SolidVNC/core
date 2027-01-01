// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "solidvnc/base/sound.h"

namespace solidvnc::rdp {

/** The number of the format of sound without compression. */
inline constexpr std::uint16_t kPcmSound = 1;

/** The bits of a sample that SessionListener::onSound() uses. */
inline constexpr std::uint16_t kSampleBits = 16;

/**
 * Tell if a listener can use a sound format.
 * @param type      The number of the format in Windows.
 * @param channels  The number of channels.
 * @param rate      The samples of one channel in each second.
 * @param bits      The bits of a sample.
 */
bool isPlayable(std::uint16_t type, std::uint16_t channels, std::uint32_t rate, std::uint16_t bits);

/** Makes samples from the bytes of an RDP server, with the volume of the server. */
class SampleReader {
public:
    /**
     * Set the volume.
     * @param volume  16 bits for the right channel, then 16 for the left.
     */
    void setVolume(std::uint32_t volume) noexcept { volume_ = volume; }

    /** Get the volume. */
    std::uint32_t volume() const noexcept { return volume_; }

    /**
     * Read samples. The function ignores a part of a sample at the end.
     * @param data      The little-endian samples.
     * @param channels  The number of channels.
     * @return The samples, which are correct until the next call.
     */
    std::span<const std::int16_t> read(std::span<const std::uint8_t> data, int channels);

private:
    std::uint32_t volume_ = 0xFFFFFFFF;
    std::vector<std::int16_t> samples_;
};

}  // namespace solidvnc::rdp
