// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

namespace solidvnc {

/** The usual bits for compressed sound with two channels, in each second. */
inline constexpr int kDefaultSoundBitRate = 128000;

/**
 * The format of sound samples. Each sample is a signed 16-bit value. With two
 * channels, the sequence is left, right, left, right.
 */
struct SoundFormat {
    int rate = 44100;  ///< The samples of one channel in each second.
    int channels = 2;  ///< 1 or 2.

    bool operator==(const SoundFormat&) const = default;
};

}  // namespace solidvnc
