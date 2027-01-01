// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <climits>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "file_link.h"
#include "solidvnc/base/disk_file.h"
#include "solidvnc/base/files.h"
#include "temporary_directory.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/** A desk whose user can change. LocalFiles does the work. */
class ChangingDesk final : public FileDesk {
public:
    /**
     * Keep the directory.
     * @param directory  The directory for the received files.
     */
    explicit ChangingDesk(std::string directory) : directory_(std::move(directory)) {}

    /** Do only the first reads and writes until the next change(). Thus a transfer cannot end. */
    void becomeSlow() { limit_ = 10; }

    /**
     * Change the user. The function closes all files.
     * @param owner  The new user, or an empty text.
     */
    void change(const std::string& owner) {
        const std::scoped_lock lock(mutex_);
        limit_ = kNoLimit;
        reads_ = writes_ = 0;
        files_.reset();
        owner_ = owner;
        if (!owner.empty()) {
            files_ = std::make_unique<LocalFiles>(directory_);
            files_->start(events_);
        }
        events_.target->onDeskChanged(owner);
    }

    void start(FileDeskListener& listener) override {
        events_.target = &listener;
        change("sam");
    }
    void receive(DeskNumber number, const FileInfo& info, const std::string& source) override {
        use([&] { files_->receive(number, info, source); });
    }
    void write(DeskNumber number, FileBlock data) override {
        use([&] {
            if (writes_++ < limit_) files_->write(number, data);
        });
    }
    void finish(DeskNumber number) override {
        use([&] { files_->finish(number); });
    }
    void open(DeskNumber number, const std::string& path) override {
        use([&] { files_->open(number, path); });
    }
    void read(DeskNumber number, std::uint64_t position, std::size_t count) override {
        use([&] {
            if (reads_++ < limit_) files_->read(number, position, count);
        });
    }
    void close(DeskNumber number, bool keepPart) override {
        use([&] { files_->close(number, keepPart); });
    }

private:
    /** Gives the results to the exchange, but not the start of LocalFiles. */
    struct Events final : FileDeskListener {
        FileDeskListener* target = nullptr;
        void onDeskChanged(const std::string&) override {}
        void onWritten(DeskNumber number, std::uint64_t position) override { target->onWritten(number, position); }
        void onSaved(DeskNumber number, const std::string& path) override { target->onSaved(number, path); }
        void onOpened(DeskNumber number, const FileInfo& info) override { target->onOpened(number, info); }
        void onRead(DeskNumber number, FileBlock data) override { target->onRead(number, std::move(data)); }
        void onFailed(DeskNumber number, FileStop reason) override { target->onFailed(number, reason); }
    };

    /**
     * Do a function if there is a user.
     * @param action  The function.
     */
    void use(const std::function<void()>& action) {
        const std::scoped_lock lock(mutex_);
        if (files_) action();
    }

    static constexpr int kNoLimit = INT_MAX;
    std::atomic<int> limit_ = kNoLimit;
    int reads_ = 0;
    int writes_ = 0;
    std::string directory_;
    Events events_;
    std::mutex mutex_;
    std::string owner_;
    std::unique_ptr<LocalFiles> files_;
};

/** The directories and the two sides of a test. */
struct Computers {
    TemporaryDirectory clientDirectory{"client"};
    TemporaryDirectory serverDirectory{"server"};
    TemporaryDirectory files{"files"};
    ChangingDesk* serverDesk = new ChangingDesk(serverDirectory.path);  ///< The side owns it.
    Side<ClientEvents> client{std::make_unique<LocalFiles>(clientDirectory.path), "the server"};
    Side<ServerEvents> server{std::unique_ptr<FileDesk>(serverDesk), "sam"};
};

/**
 * Make data that does not repeat soon.
 * @param size  The number of bytes.
 */
std::string makeData(std::size_t size) {
    std::string data(size, '\0');
    std::uint32_t value = 1;
    for (char& c : data) c = static_cast<char>((value = value * 1664525 + 1013904223) >> 24);
    return data;
}

}  // namespace

TEST_CASE("Files go in the two directions") {
    Computers test;
    const std::string large = makeData(1'500'001);
    writeFile(test.files.file("large.dat"), large);
    writeFile(test.files.file("empty"), "");
    setModified(test.files.file("large.dat"), 1'000'000'000);
    Link link(test.client, test.server);
    test.client.send(test.files.file("large.dat"));
    test.client.send(test.files.file("empty"));
    test.server.send(test.files.file("large.dat"));
    CHECK(test.client.waitFor(3, TransferStep::Done));
    CHECK(test.server.waitFor(3, TransferStep::Done));
    CHECK(readFile(test.serverDirectory.file("large.dat")) == large);
    CHECK(readFile(test.serverDirectory.file("empty")) == "");
    CHECK(readFile(test.clientDirectory.file("large.dat")) == large);
    CHECK(diskEntry(test.clientDirectory.file("large.dat"), false).modified == 1'000'000'000);
    CHECK(listDirectory(test.serverDirectory.path).size() == 2);  // There are no parts.
    for (const FileTransfer& item : test.client.exchange.transfers()) {
        CHECK(item.position == item.size);
        CHECK_FALSE(item.path.empty());
    }
    test.client.exchange.clear();
    CHECK(test.client.waitFor([](const auto& list) { return list.empty(); }));
}

TEST_CASE("A folder goes with all of its files") {
    Computers test;
    const std::string folder = test.files.file("folder");
    makeDirectory(folder);
    makeDirectory(joinPath(folder, "inner"));
    for (int i = 0; i < 20; ++i) writeFile(joinPath(folder, "f" + std::to_string(i)), std::to_string(i));
    writeFile(joinPath(joinPath(folder, "inner"), "deep"), "deep");
    Link link(test.client, test.server);
    test.client.send(folder + "/");
    CHECK(test.client.waitFor(21, TransferStep::Done));
    const std::string received = test.serverDirectory.file("folder");
    CHECK(readFile(joinPath(received, "f19")) == "19");
    CHECK(readFile(joinPath(joinPath(received, "inner"), "deep")) == "deep");
}

TEST_CASE("The user can refuse a file, and accept others") {
    Computers test;
    writeFile(test.files.file("a"), "1");
    Link link(test.client, test.server, false);
    test.server.send(test.files.file("a"));
    REQUIRE(test.client.waitFor(1, TransferStep::Question));
    CHECK(listDirectory(test.clientDirectory.path).empty());
    test.client.exchange.stop(test.client.exchange.transfers()[0].number);
    REQUIRE(test.server.waitFor(1, TransferStep::Stopped));
    CHECK(test.server.exchange.transfers()[0].reason == FileStop::Refused);
    test.server.exchange.clear();

    test.server.send(test.files.file("a"));
    REQUIRE(test.client.waitFor([](const auto& list) { return list.size() == 2 && list[1].step == TransferStep::Question; }));
    test.client.exchange.accept(test.client.exchange.transfers()[1].number);
    CHECK(test.server.waitFor(1, TransferStep::Done));
    test.server.send(test.files.file("a"));
    REQUIRE(test.client.waitFor([](const auto& list) { return list.size() == 3 && list[2].step == TransferStep::Question; }));
    test.client.exchange.acceptAll(1);
    test.server.send(test.files.file("a"));
    CHECK(test.server.waitFor(3, TransferStep::Done));
}

TEST_CASE("Files wait until the other computer permits them") {
    Computers test;
    writeFile(test.files.file("a"), "1");
    Link link(test.client, test.server);
    link.server().permit(Feature::None);
    for (int i = 0; i < 6; ++i) test.client.send(test.files.file("a"));
    CHECK(test.client.waitFor([](const auto& list) { return list.size() == 6; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    link.server().permit(Feature::FilesToServer);
    // A file that the client offered before it knew about the change is refused.
    CHECK(test.client.waitFor([](const auto& list) {
        return std::ranges::all_of(list, [](const auto& item) {
            return item.step == TransferStep::Done || item.step == TransferStep::Stopped;
        });
    }));
    const auto list = test.client.exchange.transfers();
    CHECK(std::ranges::count(list, TransferStep::Done, &FileTransfer::step) >= 2);
}

TEST_CASE("A file continues after the end of the connection") {
    Computers test;
    const std::string data = makeData(3'000'000);
    writeFile(test.files.file("large.dat"), data);
    {
        Link link(test.client, test.server);
        test.serverDesk->becomeSlow();
        test.client.send(test.files.file("large.dat"));
        REQUIRE(test.server.waitFor([](const auto& list) { return !list.empty() && list[0].position > 0; }));
    }
    CHECK(test.client.waitFor(1, TransferStep::Stopped));
    const auto parts = listDirectory(test.serverDirectory.path);
    REQUIRE(parts.size() == 1);
    CHECK(parts[0].name != "large.dat");
    // A change in the part shows that the client does not send it again. The
    // desk closes the part a moment after the end of the connection.
    DiskFile part;
    CHECK(eventually([&] { return part.open(test.serverDirectory.file(parts[0].name), DiskFile::Mode::Append); }));
    REQUIRE(part.size() < data.size());
    std::uint64_t length = part.size();
    REQUIRE(part.truncate(length - 1));
    REQUIRE(part.append(std::vector<std::uint8_t>{static_cast<std::uint8_t>(~data[length - 1])}));
    part.close();

    test.serverDesk->change("sam");
    Link link(test.client, test.server);
    test.client.send(test.files.file("large.dat"));
    CHECK(test.client.waitFor([](const auto& list) { return list.size() == 2 && list[1].step == TransferStep::Done; }));
    std::string expected = data;
    expected[length - 1] = static_cast<char>(~data[length - 1]);
    CHECK(readFile(test.serverDirectory.file("large.dat")) == expected);
}

TEST_CASE("The files of a different source never come together") {
    Computers test;
    const std::string data = makeData(3'000'000);
    writeFile(test.files.file("large.dat"), data);
    {
        Link link(test.client, test.server);
        test.serverDesk->becomeSlow();
        test.client.send(test.files.file("large.dat"));
        REQUIRE(test.server.waitFor([](const auto& list) { return !list.empty() && list[0].position > 0; }));
    }
    Side<ServerEvents> other(std::make_unique<LocalFiles>(test.serverDirectory.path), "kim");
    Link link(test.client, other);
    test.client.send(test.files.file("large.dat"));
    CHECK(other.waitFor(1, TransferStep::Done));
    CHECK(listDirectory(test.serverDirectory.path).size() == 2);  // The part of sam stays.
}

TEST_CASE("A transfer continues after a change of the desk") {
    Computers test;
    const std::string data = makeData(3'000'000);
    writeFile(test.files.file("large.dat"), data);
    Link link(test.client, test.server);
    test.serverDesk->becomeSlow();
    test.client.send(test.files.file("large.dat"));
    test.server.send(test.files.file("large.dat"));
    const auto started = [](const auto& list) { return list.size() == 2 && list[0].position > 0 && list[1].position > 0; };
    REQUIRE(test.server.waitFor(started));

    SUBCASE("The same user") {
        for (int i = 0; i < 5; ++i) {
            test.serverDesk->change("");
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            test.serverDesk->change("sam");
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        CHECK(test.client.waitFor(2, TransferStep::Done));
        CHECK(readFile(test.serverDirectory.file("large.dat")) == data);
        CHECK(readFile(test.clientDirectory.file("large.dat")) == data);
    }
    SUBCASE("A different user") {
        test.serverDesk->change("");
        test.serverDesk->change("kim");
        CHECK(test.client.waitFor(2, TransferStep::Stopped));
        CHECK(test.client.exchange.transfers()[0].reason == FileStop::Interrupted);
    }
}

TEST_CASE("A file that changes or is not there stops the transfer") {
    Computers test;
    Link link(test.client, test.server);
    const PeerNumber peer = 1;
    test.client.exchange.send(peer, {test.files.file("none"), "none"});
    test.client.exchange.send(peer, {test.files.file("none"), "../none"});
    REQUIRE(test.client.waitFor(2, TransferStep::Stopped));
    CHECK(test.client.exchange.transfers()[0].reason == FileStop::NoAccess);
    CHECK(test.server.exchange.transfers().empty());
}

TEST_CASE("The user can stop a transfer") {
    Computers test;
    writeFile(test.files.file("large.dat"), makeData(3'000'000));
    Link link(test.client, test.server);
    test.serverDesk->becomeSlow();
    test.client.send(test.files.file("large.dat"));
    REQUIRE(test.server.waitFor([](const auto& list) { return !list.empty() && list[0].position > 0; }));
    SUBCASE("The sender") { test.client.exchange.stop(1); }
    SUBCASE("The receiver") { test.server.exchange.stop(1); }
    CHECK(test.client.waitFor(1, TransferStep::Stopped));
    CHECK(test.server.waitFor(1, TransferStep::Stopped));
    // The desk deletes the part a moment later.
    CHECK(eventually([&] { return listDirectory(test.serverDirectory.path).empty(); }));
}

TEST_CASE("A print job goes to its own directory without a question") {
    Computers test;
    TemporaryDirectory prints("prints");
    Side<ClientEvents> client{std::make_unique<LocalFiles>(test.clientDirectory.path, prints.path), "the server"};
    const std::string data = makeData(200'000);
    writeFile(test.files.file("spool"), data);
    for (int i = 0; i < 4; ++i) writeFile(test.files.file(std::string("file") + char('0' + i)), "1");
    Link link(client, test.server, false);

    // The client does not answer the files, thus they use all of their places.
    for (int i = 0; i < 4; ++i) test.server.send(test.files.file(std::string("file") + char('0' + i)));
    const PrintJob job{"A / B: C", PrintFormat::Pdf, PrintSides::TwoLongEdge, true, 2};
    test.server.exchange.send(1, {test.files.file("spool"), "", job});
    test.server.exchange.send(1, {test.files.file("spool"), "", job});
    REQUIRE(client.waitFor([](const auto& list) { return list.size() == 4; }));
    CHECK(client.printJobs().empty());

    // The jobs wait for a printer.
    Printer printer;
    printer.name = "Office";
    printer.pdf = true;
    link.client().setPrinter(printer);
    REQUIRE(eventually([&] { return client.printJobs().size() == 2; }));
    for (const FileTransfer& received : client.printJobs()) {
        CHECK(received.name == job.title);
        CHECK(received.print == job);
        CHECK(readFile(received.path) == data);
    }
    CHECK(listDirectory(prints.path).size() == 2);
    CHECK(listDirectory(test.clientDirectory.path).empty());
    CHECK(test.server.waitFor([](const auto& list) { return list.back().step == TransferStep::Done; }));
}
