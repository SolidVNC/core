// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for the messages of the channel between two SolidVNC computers.
// The other fuzz tests do not get to this channel, because it needs encryption.
#include <cstdint>
#include <vector>

#include "peer_channel.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/recording.h"

using namespace solidvnc;

/**
 * Do one test.
 * @param data  The side (1 byte), and then the messages of the other computer.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) return 0;
    PeerListener listener;
    rfb::PeerChannel channel(data[0] % 2 == 0 ? rfb::PeerSide::Server : rfb::PeerSide::Client,
                             rfb::kPeerFeatures, listener);
    ReplayStream stream(std::vector<std::uint8_t>(data + 1, data + size));
    ByteReader reader(stream);
    try {
        for (;;) {
            channel.read(reader);
            for (ByteWriter message; channel.take(message);) {}
        }
    } catch (const Error&) {
        // The data has an error or an end.
    }
    return 0;
}
