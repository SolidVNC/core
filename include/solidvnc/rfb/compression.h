// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>

namespace solidvnc::rfb {

/**
 * The memory for the zstd compression: 8 MB, or 2 MB in 32-bit programs,
 * because their computers can be old. docs/benchmarks.md gives the reasons.
 */
inline constexpr std::uint64_t kDefaultCompressionMemory =
    (sizeof(void*) >= 8 ? 8 : 2) * 1024 * 1024;

}  // namespace solidvnc::rfb
