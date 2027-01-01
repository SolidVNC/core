// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "classic_mac.h"

#include <Files.h>
#include <Folders.h>
#include <Memory.h>
#include <pthread.h>

// The C library makes the path of a folder with this function.
extern "C" char* __mac_folder_path(short volume, long folder, char* buffer, size_t size);

// The C library changes a path to a Mac path with this function. The result is negative after a failure.
extern "C" int __mac_path(const char* path, unsigned char* result);

namespace solidvnc::mac {
namespace {

/** The stack of a new thread. The usual 32 KB are not sufficient for the encryption. */
constexpr std::size_t kThreadStack = 192 * 1024;

/** The stack of the main thread. The usual size is 8 KB to 32 KB. */
constexpr long kMainStack = 256 * 1024;

/**
 * Get the path of a special folder.
 * @param type  Its code.
 * @return The path, or the folder of the program if the system has no such folder.
 */
std::string folder(OSType type) {
    short volume = 0;
    long number = 0;
    char path[1024];
    if (FindFolder(kOnSystemDisk, type, true, &volume, &number) != noErr ||
        __mac_folder_path(volume, number, path, sizeof path) == nullptr) {
        return ".";
    }
    return path;
}

/** Make the stack of the main thread larger. This is possible only before the heap grows. */
[[gnu::constructor(101)]] void growStack() {
    SetApplLimit(GetApplLimit() - kMainStack);
    MaxApplZone();
}

}  // namespace

std::string preferencesFolder() { return folder(kPreferencesFolderType); }

std::string desktopFolder() { return folder(kDesktopFolderType); }

bool renameFile(const std::string& from, const std::string& to) {
    Str255 source, target;
    if (__mac_path(from.c_str(), source) < 0 || __mac_path(to.c_str(), target) < 0) return false;
    OSErr error = Rename(source, 0, target);
    if (error == dupFNErr && FSDelete(target, 0) == noErr) error = Rename(source, 0, target);
    return error == noErr;
}

}  // namespace solidvnc::mac

#undef pthread_create
extern "C" int pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);

/**
 * Replaces pthread_create() in our programs. Refer to CMakeLists.txt. The
 * parameters are those of pthread_create().
 */
extern "C" int solidvnc_create_thread(pthread_t* thread, const pthread_attr_t* attributes, void* (*start)(void*),
                                      void* argument) {
    pthread_attr_t larger;
    pthread_attr_init(&larger);
    pthread_attr_setstacksize(&larger, solidvnc::mac::kThreadStack);
    const int result = pthread_create(thread, attributes != nullptr ? attributes : &larger, start, argument);
    pthread_attr_destroy(&larger);
    return result;
}
