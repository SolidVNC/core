// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "solidvnc/base/stream.h"
#include "solidvnc/record/player.h"

/** Recordings on the disk. All paths are UTF-8 text. */
namespace solidvnc::record {

/** The end of the file names. It has three letters, because DOS accepts no more. */
inline constexpr std::string_view kFileExtension = ".svr";

/**
 * Make a file for a Recorder. Only its owner can read it. Windows uses the
 * permissions of the directory.
 * @param path  The path. The function does not replace a file.
 * @throws std::runtime_error  There is such a file, or the program cannot make it.
 *                             The message is for a person.
 */
std::unique_ptr<OutputStream> createRecording(const std::string& path);

/**
 * Open a file for a Player. The recorder can write the file at the same time,
 * but the player then shows only the part up to now.
 * @param path  The path.
 * @throws std::runtime_error  The program cannot open the file. The message is for a person.
 */
std::unique_ptr<Source> openRecording(const std::string& path);

}  // namespace solidvnc::record
