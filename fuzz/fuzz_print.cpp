// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for the page images of a print job.
#include <cstdint>
#include <span>

#include "solidvnc/base/error.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/print/page_images.h"
#include "zstd_codec.h"

using namespace solidvnc;

/**
 * Do one test.
 * @param data  The pages before the compression. Random data is almost never correct zstd data.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    rfb::ZstdWriter zstd;
    ByteWriter file;
    zstd.compress({data, size}, 1, rfb::kMinWindowLog, file);
    ReplayStream stream({file.data().begin(), file.data().end()});
    print::PageImageReader reader(stream);
    try {
        while (const auto format = reader.nextPage()) {
            std::vector<std::uint8_t> row(format->rowBytes());
            // The test does not read all rows of a large page.
            for (int i = 0; i < 1000 && reader.readRow(row); ++i) {}
        }
    } catch (const Error&) {
        // The data has an error or an end.
    }
    return 0;
}
