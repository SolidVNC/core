// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <utility>

#include "solidvnc/base/stream.h"

namespace solidvnc::test {

/**
 * Make two streams with a connection between them in memory. The data that
 * goes in one stream comes out of the other stream. A stream that is deleted
 * closes the connection.
 */
std::pair<std::unique_ptr<Stream>, std::unique_ptr<Stream>> makePipe();

}  // namespace solidvnc::test
