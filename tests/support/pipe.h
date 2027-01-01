// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <memory>
#include <utility>

#include "solidvnc/base/stream.h"

namespace solidvnc::test {

/** A time limit that is sufficient for a handshake. */
#ifdef SOLIDVNC_CLASSIC_MAC
// The encryption alone can need some seconds in the simulator.
inline constexpr std::chrono::milliseconds kHandshakeTime{8000};
#else
inline constexpr std::chrono::milliseconds kHandshakeTime{1500};
#endif

/**
 * Make two streams with a connection between them in memory. The data that
 * goes in one stream comes out of the other stream. A stream that is deleted
 * closes the connection.
 */
std::pair<std::unique_ptr<Stream>, std::unique_ptr<Stream>> makePipe();

}  // namespace solidvnc::test
