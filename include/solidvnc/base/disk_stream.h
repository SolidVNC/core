// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <string>

#include "solidvnc/base/stream.h"

namespace solidvnc {

/**
 * Make a file that only the user of this program can read, and write to it.
 * After a failure, for example if the disk is full, write() throws
 * std::runtime_error.
 * @param path  The UTF-8 path.
 * @throws std::runtime_error  There is a file with this name, or the program cannot make it.
 */
std::unique_ptr<OutputStream> createDiskStream(const std::string& path);

/**
 * Read a file from its start. After a failure, readSome() throws std::runtime_error.
 * @param path  The UTF-8 path.
 * @throws std::runtime_error  The program cannot open the file.
 */
std::unique_ptr<InputStream> openDiskStream(const std::string& path);

}  // namespace solidvnc
