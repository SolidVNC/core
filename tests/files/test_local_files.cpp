// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "solidvnc/base/disk_file.h"
#include "solidvnc/base/files.h"
#include "solidvnc/files/local_files.h"
#include "temporary_directory.h"

using namespace solidvnc;
using solidvnc::test::TemporaryDirectory;

namespace {

/** Keeps the results as text. */
class DeskLog final : public FileDeskListener {
public:
    void onDeskChanged(const std::string&) override {}
    void onWritten(DeskNumber number, std::uint64_t position) override {
        add(number, "written " + std::to_string(position));
    }
    void onSaved(DeskNumber number, const std::string& path) override { add(number, "saved " + path); }
    void onOpened(DeskNumber number, const FileInfo& info) override {
        add(number, "opened " + info.name + " " + std::to_string(info.size));
    }
    void onRead(DeskNumber number, FileBlock data) override {
        add(number, "read " + std::string(data->begin(), data->end()));
    }
    void onFailed(DeskNumber number, FileStop reason) override {
        add(number, "failed " + std::to_string(static_cast<int>(reason)));
    }

    /** Wait for the next result. */
    std::string next() {
        std::unique_lock lock(mutex_);
        REQUIRE(changed_.wait_for(lock, std::chrono::seconds(60), [this] { return used_ < results_.size(); }));
        return results_[used_++];
    }

private:
    /**
     * Keep a result.
     * @param number  The file.
     * @param text    The result.
     */
    void add(DeskNumber number, const std::string& text) {
        const std::scoped_lock lock(mutex_);
        results_.push_back(std::to_string(number) + " " + text);
        changed_.notify_all();
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<std::string> results_;
    std::size_t used_ = 0;
};

/** Make a part of a file from text. */
FileBlock block(const std::string& text) {
    return std::make_shared<const std::vector<std::uint8_t>>(text.begin(), text.end());
}

}  // namespace

TEST_CASE("DiskFile reads and writes at a position") {
    const TemporaryDirectory directory("disk");
    const std::string path = directory.file("a.txt");
    DiskFile file;
    CHECK_FALSE(file.open(path, DiskFile::Mode::Read));
    REQUIRE(file.open(path, DiskFile::Mode::Append));
    CHECK(file.append(*block("one two")));
    std::vector<std::uint8_t> data(3);
    CHECK(file.read(4, data) == 3);
    CHECK(data == *block("two"));
    DiskFile other;
#if !defined(__MSDOS__) && !defined(macintosh)  // They do not lock files, or not always.
    CHECK_FALSE(other.open(path, DiskFile::Mode::Append));
#endif
    CHECK(other.open(path, DiskFile::Mode::Read));
    other.close();
    CHECK(file.read(7, data) == 0);
    CHECK(file.truncate(3));
    CHECK(file.append(*block("!")));
    CHECK(file.size() == 4);
    CHECK(file.close());
    CHECK(readFile(path) == "one!");
    REQUIRE(file.open(path, DiskFile::Mode::Append));
    CHECK(file.read(0, data) == 3);
    CHECK(file.append(*block("?")));
    file.close();
    CHECK(readFile(path) == "one!?");
    CHECK_FALSE(file.open(directory.path, DiskFile::Mode::Read));

    writeFile(directory.file("b.txt"), "b");
    CHECK_FALSE(renameToNewFile(path, directory.file("b.txt")));
    CHECK(renameToNewFile(path, directory.file("c.txt")));
    const auto entries = listDirectory(directory.path);
    REQUIRE(entries.size() == 2);
    CHECK(diskEntry(directory.path, false).type == DiskEntryType::Directory);
    CHECK(diskEntry(path, false).type == DiskEntryType::None);
    setModified(directory.file("c.txt"), 1'000'000'000);
    CHECK(diskEntry(directory.file("c.txt"), false).modified == 1'000'000'000);
}

TEST_CASE("LocalFiles never replaces a file") {
    const TemporaryDirectory directory("local");
    writeFile(directory.file("a.txt"), "old");
    DeskLog log;
    LocalFiles files(directory.path);
    files.start(log);
    for (DeskNumber number = 1; number <= 2; ++number) {
        files.receive(number, {"a.txt", 3, 0}, "sam");
        CHECK(log.next() == std::to_string(number) + " written 0");
        files.write(number, block("new"));
        CHECK(log.next() == std::to_string(number) + " written 3");
        files.finish(number);
        CHECK(log.next().find("saved") != std::string::npos);
    }
    CHECK(readFile(directory.file("a.txt")) == "old");
    const auto entries = listDirectory(directory.path);
    REQUIRE(entries.size() == 3);
    for (const DiskEntry& entry : entries) CHECK(entry.size == 3);
}

TEST_CASE("LocalFiles keeps a part, and refuses an incorrect length") {
    const TemporaryDirectory directory("local");
    DeskLog log;
    LocalFiles files(directory.path);
    files.start(log);
    files.receive(1, {"a.txt", 6, 0}, "sam");
    files.write(1, block("one"));
    files.close(1, true);
    files.receive(2, {"a.txt", 6, 0}, "sam");
    files.receive(3, {"a.txt", 6, 0}, "sam");  // Two transfers do not use one part.
    files.receive(4, {"a.txt", 6, 1}, "sam");  // This is a different file.
    files.finish(2);
    for (const char* const result : {"1 written 0", "1 written 3", "2 written 3", "3 written 0", "4 written 0", "2 failed 5"}) {
        CHECK(log.next() == result);
    }
    files.close(4, true);
    files.receive(5, {"no-file/a", 1, 0}, "sam");
    CHECK(log.next() == "5 written 0");
}

TEST_CASE("LocalFiles does all of its work before its end") {
    const TemporaryDirectory directory("local");
    DeskLog log;
    {
        LocalFiles files(directory.path);
        files.start(log);
        files.receive(1, {"a.txt", 1000, 0}, "sam");
        for (int i = 0; i < 1000; ++i) files.write(1, block("1"));
        files.finish(1);
    }
    CHECK(readFile(directory.file("a.txt")) == std::string(1000, '1'));
}

TEST_CASE("LocalFiles reads a file in parts") {
    const TemporaryDirectory directory("local");
    writeFile(directory.file("a.txt"), "one two");
    DeskLog log;
    LocalFiles files(directory.path);
    files.start(log);
    files.open(1, directory.file("a.txt"));
    files.read(1, 4, 100);
    files.read(1, 7, 100);
    files.close(1, false);
    files.read(1, 0, 100);
    files.open(2, directory.file("none"));
    for (const char* const result : {"1 opened a.txt 7", "1 read two", "1 read ", "2 failed 2"}) {
#ifdef __MSDOS__
        if (std::string(result).find("opened") != std::string::npos) {
            CHECK(log.next().ends_with(" 7"));  // DOS can use capital letters.
            continue;
        }
#endif
        CHECK(log.next() == result);
    }
}

#if !defined(_WIN32) && !defined(__MSDOS__) && !defined(macintosh)
TEST_CASE("LocalFiles does not follow a link") {
    const TemporaryDirectory directory("local");
    const TemporaryDirectory other("other");
    REQUIRE(symlink("../other", directory.file("link").c_str()) == 0);
    writeFile(other.file("b.txt"), "b");
    DeskLog log;
    LocalFiles files(directory.path);
    files.start(log);
    files.receive(1, {"link/a.txt", 1, 0}, "sam");
    CHECK(log.next() == "1 failed 2");
    CHECK(listDirectory(other.path).size() == 1);
    CHECK(filesToSend(directory.path).empty());
    CHECK(filesToSend(directory.file("link")).size() == 1);  // The user selected this link.
    writeFile(directory.file("a:b\\c."), "");
    REQUIRE(filesToSend(directory.path).size() == 1);
    CHECK(filesToSend(directory.path)[0].name == "local/a_b_c_");
}
#endif
