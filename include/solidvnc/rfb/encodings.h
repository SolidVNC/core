// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>

/** The numbers from the public list of RFB encodings, and those of SolidVNC. */
namespace solidvnc::rfb::encoding {

inline constexpr std::int32_t kRaw = 0;
inline constexpr std::int32_t kCopyRect = 1;
inline constexpr std::int32_t kRre = 2;
inline constexpr std::int32_t kHextile = 5;
inline constexpr std::int32_t kZlib = 6;
inline constexpr std::int32_t kTight = 7;
inline constexpr std::int32_t kTrle = 15;
inline constexpr std::int32_t kZrle = 16;
inline constexpr std::int32_t kH264 = 50;  ///< "Open H.264", for video.

/**
 * ZRLE tiles that zstd compressed, with one more type of tile for photos.
 *
 * The public list has no number for zstd. These numbers ("SZ") are not in the
 * list, and no other program uses them. Replace them when the list has a number.
 */
inline constexpr std::int32_t kZstd = 0x535A0001;

// These numbers do not contain pixels. They tell the server about a function.
inline constexpr std::int32_t kFirstCompressLevel = -256;  ///< Level 0. Level 9 is -247.
inline constexpr std::int32_t kDesktopSize = -223;
inline constexpr std::int32_t kLastRect = -224;
inline constexpr std::int32_t kCursor = -239;
inline constexpr std::int32_t kDesktopName = -307;
inline constexpr std::int32_t kExtendedDesktopSize = -308;

/** The client has the channel between two SolidVNC computers. */
inline constexpr std::int32_t kPeerChannel = 0x535A0002;

/** Add the largest zstd window of the client, as a power of 2. */
inline constexpr std::int32_t kFirstZstdWindow = 0x535A0100;
inline constexpr std::int32_t kLastZstdWindow = kFirstZstdWindow + 31;

/**
 * Tell if only SolidVNC uses a number.
 * @param number  The number.
 */
inline constexpr bool isOurs(std::int32_t number) noexcept { return number >> 16 == 0x535A; }

}  // namespace solidvnc::rfb::encoding
