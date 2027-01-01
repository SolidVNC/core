// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <optional>
#include <string>
#include <string_view>

/** File functions that accept UTF-8 paths on all systems, Windows 95 included. */
namespace solidvnc {

/** The users who can read a new file. */
enum class FileAccess {
    Default,  ///< The system selects the users.
    Owner,    ///< Only the owner. On Windows, the directory of the file selects the users.
};

/**
 * Read a full file.
 * @param path  The UTF-8 path.
 * @return The contents, or nothing if the program cannot read the file.
 */
std::optional<std::string> readFile(const std::string& path);

/**
 * Write a full file. A failure does not damage the old file.
 * @param path      The UTF-8 path.
 * @param contents  The new contents.
 * @param access    The users who can read the file. The limit is active before
 *                  the file has contents.
 * @throws std::runtime_error  The program cannot write the file.
 */
void writeFile(const std::string& path, std::string_view contents,
               FileAccess access = FileAccess::Default);

/**
 * Delete a file. The function does nothing if there is no file.
 * @param path  The UTF-8 path.
 */
void removeFile(const std::string& path);

/**
 * Make one directory that only this user can open. On Windows, the parent
 * directory selects the users.
 * @param path  The UTF-8 path. The function does nothing if the directory is
 *              there, or if there is no parent directory.
 */
void makeDirectory(const std::string& path);

/**
 * Get the directory for the settings, and make it if necessary.
 *
 * The environment variable SOLIDVNC_CONFIG_DIR replaces the default of the
 * system: "SolidVNC" in %APPDATA% or in the Windows directory on Windows, in
 * ~/Library/Application Support on macOS, "SETTINGS" in the directory of the
 * program on DOS, and "solidvnc" in $XDG_CONFIG_HOME or ~/.config on other
 * systems.
 */
std::string settingsDirectory();

/**
 * Get the directory of the user for files from other computers, and make it
 * if necessary. This is the download directory of the system, "My Documents"
 * on older Windows versions, and "DOWNLOAD" in the directory of the program on
 * DOS.
 */
std::string downloadsDirectory();

/**
 * Join a directory and a file name.
 * @param directory  The directory.
 * @param name       The name in the directory.
 */
std::string joinPath(const std::string& directory, std::string_view name);

/**
 * Get an environment variable as UTF-8 text.
 * @param name  The name.
 * @return The value, or an empty text.
 */
std::string environment(const char* name);

}  // namespace solidvnc
