// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "solidvnc/base/files.h"
#include "solidvnc/base/unicode.h"

using namespace solidvnc;

namespace {

/** A file that goes away at the end of a test. */
struct TemporaryFile {
    std::string path;

    /**
     * Keep the name, and delete an old file.
     * @param name  The name in the current directory.
     */
    explicit TemporaryFile(std::string name) : path(std::move(name)) { std::remove(path.c_str()); }
    ~TemporaryFile() { std::remove(path.c_str()); }
};

}  // namespace

TEST_CASE("Unicode text changes to wide text and back") {
    const std::string text = "A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80";  // A, e acute, euro, emoji
    CHECK(wideToUtf8(utf8ToWide(text)) == text);
    CHECK(utf8ToWide(text).size() == (sizeof(wchar_t) == 2 ? 5 : 4));
}

TEST_CASE("Wrong UTF-8 gives the replacement character") {
    const std::string replacement = "\xEF\xBF\xBD";
    CHECK(wideToUtf8(utf8ToWide("a\xFF" "b")) == "a" + replacement + "b");
    CHECK(wideToUtf8(utf8ToWide("\xE2\x82")).substr(0, 3) == replacement);
    CHECK(wideToUtf8(utf8ToWide("\xC0\xAF")).find('/') == std::string::npos);
}

TEST_CASE("A file keeps its contents") {
    const TemporaryFile file("test-file.txt");
    CHECK_FALSE(readFile(file.path));
    writeFile(file.path, "one");
    writeFile(file.path, std::string("t\0wo\n", 5));
    REQUIRE(readFile(file.path));
    CHECK(*readFile(file.path) == std::string("t\0wo\n", 5));
    CHECK_THROWS_AS(writeFile("no-such-directory/file", "x"), std::runtime_error);
}

TEST_CASE("The name of a file can have all characters") {
    const TemporaryFile file("test-\xC3\xA9.txt");
    writeFile(file.path, "one");
    CHECK(readFile(file.path) == "one");
}

TEST_CASE("The program can delete a file two times") {
    const TemporaryFile file("test-delete.txt");
    writeFile(file.path, "one");
    removeFile(file.path);
    CHECK_FALSE(readFile(file.path));
    CHECK_NOTHROW(removeFile(file.path));
}

TEST_CASE("A directory that is there keeps its files") {
    // The name stays, because std::remove() cannot delete a directory on Windows.
    makeDirectory("test-directory");
    const TemporaryFile file(joinPath("test-directory", "one.txt"));
    writeFile(file.path, "one");
    makeDirectory("test-directory");
    CHECK(readFile(file.path) == "one");
    CHECK_NOTHROW(makeDirectory(joinPath("test-missing", "directory")));
    CHECK_THROWS_AS(writeFile(joinPath(joinPath("test-missing", "directory"), "one.txt"), "x"), std::runtime_error);
}

// Windows and DOS have no file mode for the users.
#if !defined(_WIN32) && !defined(__MSDOS__) && !defined(macintosh)
TEST_CASE("Only the owner can read a private file") {
    const TemporaryFile file("test-private.txt");
    const TemporaryFile old(file.path + ".new");
    writeFile(old.path, "an old file that all users can read");
    writeFile(file.path, "public");
    writeFile(file.path, "private", FileAccess::Owner);
    struct stat status {};
    REQUIRE(::stat(file.path.c_str(), &status) == 0);
    CHECK((status.st_mode & 0777) == 0600);
    CHECK(readFile(file.path) == "private");
}
#endif
