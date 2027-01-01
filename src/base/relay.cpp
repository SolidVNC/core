// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/relay.h"

#include <array>
#include <thread>

#include "solidvnc/base/error.h"

namespace solidvnc {
namespace {

/**
 * Copy the data of one direction until the end, then stop the two connections.
 * @param from  The source.
 * @param to    The destination.
 */
void copy(Stream& from, Stream& to) noexcept {
    try {
        std::array<std::uint8_t, 16 * 1024> data;
        while (const std::size_t got = from.readSome(data)) to.write(std::span(data).first(got));
    } catch (const Error&) {
        // A failed connection is a usual end of a relay.
    }
    from.shutdown();
    to.shutdown();
}

}  // namespace

void relay(Stream& first, Stream& second) {
    std::thread other([&] { copy(second, first); });
    copy(first, second);
    other.join();
}

}  // namespace solidvnc
