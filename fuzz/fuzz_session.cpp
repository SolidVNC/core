// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for all of the data that a VNC server can send.
#include "fake_codec.h"
#include "solidvnc/rfb/client_session.h"
#include "viewer.h"

using namespace solidvnc;

/**
 * Do one test.
 * @param data  The data of the server.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const test::FakeCodec codec;
    rfb::ClientOptions options;
    options.video = &codec;
    // A small limit keeps the test fast.
    options.maxPixels = 256 * 256;
    options.maxClipboard = 4096;
    fuzzClient<rfb::ClientSession>(data, size, options);
    return 0;
}
