// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The file format of the session recordings. Refer to docs/session-recordings.md.
#pragma once

#include <chrono>
#include <cstdint>
#include <string_view>

namespace solidvnc::record {

inline constexpr std::string_view kMagic = "SolidVNC session";  ///< The first 16 bytes.
inline constexpr std::uint32_t kVersion = 1;
inline constexpr std::size_t kHeaderSize = 28;       ///< The magic, the version and the start time.
inline constexpr std::size_t kBlockHeaderSize = 9;   ///< The type, the time and the size.
inline constexpr std::uint32_t kMaxBlock = 8 * 1024 * 1024;
inline constexpr std::string_view kEndMagic = "SVNCEND\n";
inline constexpr std::size_t kTrailerSize = 16;      ///< The position of the end block and kEndMagic.

/** The types of the blocks. */
enum class BlockType : std::uint8_t {
    Start = 1,        ///< A new segment: the size and the screens.
    Picture = 2,      ///< Rectangles. More of them come for the same time.
    LastPicture = 3,  ///< Rectangles. The picture is then complete.
    Cursor = 4,
    Name = 5,
    Sound = 6,
    Chat = 7,
    End = 8,          ///< The list of the segments.
};

/** Get the time of a clock that does not change with the time of the day, in milliseconds. */
inline std::uint64_t clockMs() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

}  // namespace solidvnc::record
