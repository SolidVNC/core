// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "samples.h"

#include <cstring>

namespace solidvnc::rdp {

bool isPlayable(std::uint16_t type, std::uint16_t channels, std::uint32_t rate,
                std::uint16_t bits) {
    constexpr std::uint32_t kMinRate = 4000;
    constexpr std::uint32_t kMaxRate = 192000;
    return type == kPcmSound && bits == kSampleBits && (channels == 1 || channels == 2) &&
           rate >= kMinRate && rate <= kMaxRate;
}

std::span<const std::int16_t> SampleReader::read(std::span<const std::uint8_t> data, int channels) {
    constexpr std::uint32_t kFullVolume = 0xFFFF;
    const auto count = static_cast<std::size_t>(channels);
    samples_.resize(data.size() / (count * sizeof(std::int16_t)) * count);
    if (samples_.empty()) return {};
    // The data is little-endian, as the processors of all our systems. It can
    // have an address that is not correct for 16-bit values.
    std::memcpy(samples_.data(), data.data(), samples_.size() * sizeof(std::int16_t));
    if (volume_ != 0xFFFFFFFF) {
        for (std::size_t i = 0; i < samples_.size(); ++i) {
            const std::uint32_t volume = i % count == 0 ? volume_ & kFullVolume : volume_ >> 16;
            samples_[i] = static_cast<std::int16_t>(std::int64_t{samples_[i]} * volume / kFullVolume);
        }
    }
    return samples_;
}

}  // namespace solidvnc::rdp
