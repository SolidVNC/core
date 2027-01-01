// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for all of the data that a Citrix server can send.
#include "solidvnc/ica/client_session.h"
#include "viewer.h"

using namespace solidvnc;

/**
 * Do one test.
 * @param data  The data of the server.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    ica::ClientOptions options;
    // A small limit keeps the test fast.
    options.maxPixels = 256 * 256;
    // With a random key, the same input gives different results.
    options.basicKey = std::uint8_t{0xA4};
    fuzzClient<ica::ClientSession>(data, size, options);
    return 0;
}
