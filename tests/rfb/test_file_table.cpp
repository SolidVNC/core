// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// File transfers between the two sides of the channel, without a network.
#include <doctest/doctest.h>

#include <map>
#include <string>
#include <vector>

#include "peer_channel.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/recording.h"

using namespace solidvnc;
using namespace solidvnc::rfb;

namespace {

using Bytes = std::vector<std::uint8_t>;
using W = ByteWriter;

constexpr Feature kAll = Feature::FilesToServer | Feature::FilesToClient;
constexpr std::uint8_t kFiles = 2;  ///< The number of this part of the channel.

/** One side of the channel with a log of its events. */
class Side : public PeerListener {
public:
    /**
     * Make a side.
     * @param side       The side.
     * @param permitted  The features that it permits.
     */
    explicit Side(PeerSide side, Feature permitted = kAll)
        : channel(side, permitted, *this, [] {}) {}

    void onPrinterChanged(const Printer& changed) override { printers.push_back(changed); }
    void onFileOffered(FileId id, const FileInfo& info) override { offers[id] = info; }
    void onFileAccepted(FileId, std::uint64_t position) override { accepted = position; }
    void onFileData(FileId id, std::span<const std::uint8_t> data) override {
        received[id].insert(received[id].end(), data.begin(), data.end());
    }
    void onFileConfirmed(FileId, std::uint64_t position) override { confirmed = position; }
    void onFileEnded(FileId id) override { ended.push_back(id); }
    void onFileSaved(FileId id) override { saved.push_back(id); }
    void onFileStopped(FileId id, FileStop reason) override { stopped[id] = reason; }

    /**
     * Read messages from the other computer.
     * @param data  The messages.
     */
    void read(std::span<const std::uint8_t> data) {
        ReplayStream stream({data.begin(), data.end()});
        ByteReader reader(stream);
        try {
            while (reader.u8() == 0x53) channel.read(reader);
        } catch (const ServerClosedError&) {
            // This is the end of the data.
        }
    }

    /**
     * Read one message about a file.
     * @param data  The data of the message.
     */
    void readFile(const ByteWriter& data) {
        read(W().u8(0x53).u8(kFiles).u16(static_cast<std::uint16_t>(data.size()))
                 .bytes(data.data()).data());
    }

    PeerFiles& files() { return channel.files(); }

    std::vector<Printer> printers;
    std::map<FileId, FileInfo> offers;
    std::map<FileId, Bytes> received;
    std::map<FileId, FileStop> stopped;
    std::vector<FileId> ended, saved;
    std::uint64_t accepted = 0, confirmed = 0;
    PeerChannel channel;
};

/** A client and a server that permit files. */
struct Pair {
    /**
     * Start the channel.
     * @param permitted  The features that the two sides permit.
     */
    explicit Pair(Feature permitted = kAll)
        : client(PeerSide::Client, permitted), server(PeerSide::Server, permitted) {
        server.channel.start();
        exchange();
    }

    /** Move all messages to the other side. */
    void exchange() {
        while (move(client, server) || move(server, client)) {}
    }

    /**
     * Move one message.
     * @param from  The side that has the message.
     * @param to    The other side.
     * @return False if there is no message.
     */
    static bool move(Side& from, Side& to) {
        ByteWriter message;
        if (!from.channel.take(message)) return false;
        to.read(message.data());
        return true;
    }

    Side client;
    Side server;
};

/**
 * Make the data of a file.
 * @param size  The number of bytes.
 */
Bytes makeFile(std::size_t size) {
    Bytes data(size);
    for (std::size_t i = 0; i < size; ++i) data[i] = static_cast<std::uint8_t>(i * 7 + i / 256);
    return data;
}

}  // namespace

TEST_CASE("A file goes to the other computer in small pieces") {
    Pair pair;
    bool toServer = false;
    SUBCASE("To the server") { toServer = true; }
    SUBCASE("To the client") { toServer = false; }
    Side& from = toServer ? pair.client : pair.server;
    Side& to = toServer ? pair.server : pair.client;
    const Bytes file = makeFile(100000);

    const FileId id = from.files().offer({"photos/new \xC3\xBC.jpg", file.size(), -5});
    REQUIRE(id != 0);
    CHECK(from.files().room(id) == 0);
    CHECK_FALSE(from.files().send(id, std::span(file).first(1)));
    pair.exchange();
    REQUIRE(to.offers.contains(id));
    CHECK(to.offers[id].name == "photos/new \xC3\xBC.jpg");
    CHECK(to.offers[id].size == file.size());
    CHECK(to.offers[id].modified == -5);

    // The receiver has the first 1000 bytes from an earlier session.
    CHECK_FALSE(to.files().accept(id, file.size() + 1));
    REQUIRE(to.files().accept(id, 1000, 40000));
    CHECK_FALSE(to.files().accept(id));
    to.received[id].assign(file.begin(), file.begin() + 1000);
    pair.exchange();
    CHECK(from.accepted == 1000);

    std::size_t position = 1000;
    while (position < file.size()) {
        const std::size_t room = from.files().room(id);
        REQUIRE(room > 0);
        CHECK(room <= 40000);
        CHECK_FALSE(from.files().send(id, std::span(file).first(room + 1)));
        REQUIRE(from.files().send(id, std::span(file).subspan(position, room)));
        position += room;
        CHECK_FALSE(from.files().room(id));
        CHECK(from.files().end(id) == (position == file.size()));
        pair.exchange();
        CHECK(to.received[id].size() == position);
        CHECK_FALSE(to.files().confirm(id, position + 1));
        CHECK(to.files().confirm(id, position));
        pair.exchange();
    }
    CHECK(to.ended == std::vector{id});
    CHECK(to.received[id] == file);
    CHECK(from.saved.empty());
    CHECK(to.files().saved(id));
    CHECK_FALSE(to.files().saved(id));
    pair.exchange();
    CHECK(from.saved == std::vector{id});
    CHECK_FALSE(from.files().stop(id, FileStop::Cancelled));
}

TEST_CASE("An empty file has no data") {
    Pair pair;
    const FileId id = pair.client.files().offer({"empty", 0, 0});
    pair.exchange();
    REQUIRE(pair.server.files().accept(id));
    pair.exchange();
    CHECK(pair.client.files().end(id));
    pair.exchange();
    CHECK(pair.server.ended == std::vector{id});
}

TEST_CASE("The two sides can stop a transfer") {
    Pair pair;
    const FileId id = pair.client.files().offer({"a", 100000, 0});
    pair.exchange();
    SUBCASE("The receiver refuses the offer") {
        CHECK(pair.server.files().stop(id, FileStop::Refused));
        pair.exchange();
        CHECK(pair.client.stopped == std::map<FileId, FileStop>{{id, FileStop::Refused}});
    }
    SUBCASE("The sender removes the data that waits") {
        pair.server.files().accept(id);
        pair.exchange();
        CHECK(pair.client.files().send(id, makeFile(100000)));
        CHECK(pair.client.files().stop(id, FileStop::Interrupted));
        pair.exchange();
        CHECK(pair.server.received.empty());
        CHECK(pair.server.stopped == std::map<FileId, FileStop>{{id, FileStop::Interrupted}});
    }
    SUBCASE("Data that is on its way is not an error") {
        pair.server.files().accept(id);
        pair.exchange();
        CHECK(pair.client.files().send(id, makeFile(100000)));
        CHECK(pair.client.files().end(id));
        CHECK(pair.server.files().stop(id, FileStop::DiskFull));
        while (Pair::move(pair.client, pair.server)) {}
        pair.exchange();
        CHECK(pair.server.received.empty());
        CHECK(pair.client.stopped == std::map<FileId, FileStop>{{id, FileStop::DiskFull}});
    }
    CHECK(pair.client.files().room(id) == 0);
    CHECK_FALSE(pair.client.files().stop(id, FileStop::Cancelled));
    CHECK_FALSE(pair.server.files().accept(id));
}

TEST_CASE("There is a limit for the number of transfers in each direction") {
    Pair pair;
    std::vector<FileId> ids;
    for (int i = 0; i < kMaxFileTransfers; ++i) {
        ids.push_back(pair.client.files().offer({"a", 1, 0}));
        CHECK(ids.back() != 0);
    }
    CHECK(pair.client.files().offer({"a", 1, 0}) == 0);
    CHECK(pair.server.files().offer({"a", 1, 0}) != 0);
    pair.exchange();
    CHECK(pair.client.files().stop(ids[0], FileStop::Cancelled));
    CHECK(pair.client.files().offer({"a", 1, 0}) != 0);
    pair.exchange();
    CHECK(pair.server.offers.size() == kMaxFileTransfers + 1);
}

TEST_CASE("Each direction has its own permission") {
    Pair pair;
    const FileId up = pair.client.files().offer({"up", 1, 0});
    const FileId down = pair.server.files().offer({"down", 1, 0});
    pair.exchange();
    pair.server.channel.permit(Feature::FilesToClient);
    CHECK_FALSE(pair.server.files().accept(up));
    // This offer goes before the client knows the new permission.
    const FileId late = pair.client.files().offer({"late", 1, 0});
    CHECK(late != 0);
    while (Pair::move(pair.client, pair.server)) {}
    CHECK_FALSE(pair.server.offers.contains(late));
    SUBCASE("The client knows the change") { pair.exchange(); }
    SUBCASE("The server permits the files again immediately") {
        const FileId second = pair.client.files().offer({"second", 1, 0});
        pair.server.channel.permit(kAll);
        // The offer comes after the change, but the client stops it then.
        while (Pair::move(pair.client, pair.server)) {}
        CHECK(pair.server.offers.contains(second));
        pair.exchange();
        CHECK(pair.server.stopped.contains(second));
        CHECK(pair.client.files().offer({"third", 1, 0}) != 0);
        pair.server.channel.permit(Feature::FilesToClient);
        pair.exchange();
    }
    CHECK(pair.client.stopped[up] == FileStop::Refused);
    CHECK(pair.client.stopped[late] == FileStop::Refused);
    CHECK(pair.client.files().offer({"up", 1, 0}) == 0);
    CHECK(pair.client.files().accept(down));

    pair.server.channel.close();
    CHECK_FALSE(pair.server.channel.hasOutput());
    CHECK_FALSE(pair.server.files().stop(down, FileStop::Cancelled));
}

TEST_CASE("A file name from a different computer must be safe") {
    for (const char* const name :
         {"a", ".profile", "a b.txt", "x/y/z", "...a", "\xE6\x96\x87.txt", "console", "com", "com10",
          "lpt1a", "nul_", "a/com.d"}) {
        CAPTURE(name);
        CHECK(isSafeFileName(name));
    }
    for (const char* const name :
         {"", ".", "..", "/a", "a/", "a//b", "../a", "a/../b", "a/..", "a\\b", "c:a", "a:stream",
          "a\n", "a\x7F", "a.", "a ", "a./b", "nul", "NUL.txt", "a/Con", "com1", "Com1.x", "LPT9 .x",
          "com\xC2\xB2", "CONIN$", "\xFF", "a\xC0\xAF" "b"}) {
        CAPTURE(name);
        CHECK_FALSE(isSafeFileName(name));
    }
    CHECK(isSafeFileName(std::string(1024, 'x')));
    CHECK_FALSE(isSafeFileName(std::string(1025, 'x')));
    CHECK_FALSE(isSafeFileName(std::string_view("a\0b", 3)));

    Pair pair;
    CHECK(pair.client.files().offer({"../a", 1, 0}) == 0);
    pair.server.readFile(W().u8(1).u32(7).pad(16).text("../a"));
    CHECK(pair.server.offers.empty());
    ByteWriter answer;
    REQUIRE(pair.server.channel.take(answer));
    CHECK(Bytes(answer.data().begin() + 4, answer.data().end()) == Bytes{6, 0, 0, 0, 7, 1});
}

TEST_CASE("Incorrect messages about files are an error") {
    Pair pair;
    const FileId up = pair.client.files().offer({"up", 50000, 0});
    const FileId down = pair.server.files().offer({"down", 10, 0});
    pair.exchange();
    REQUIRE(pair.server.files().accept(up, 0, 20));
    Side& server = pair.server;
    const auto fails = [&](const ByteWriter& data) {
        CHECK_THROWS_AS(server.readFile(data), ProtocolError);
    };
    const auto offer = [](FileId id) { return W().u8(1).u32(id).pad(16).text("a"); };

    SUBCASE("Short") {
        for (std::uint8_t type = 1; type <= 7; ++type) fails(W().u8(type).u16(0));
        fails(W().u8(1).u32(9).pad(15));
        fails(W().u8(2).u32(down).pad(11));
        fails(W().u8(3).u32(up));
        fails(W().u8(4).u32(down).pad(7));
        fails(W().u8(6).u32(up));
    }
    SUBCASE("Offer") {
        fails(offer(up));
        fails(offer(2));
        for (FileId id = 11; id < 17; id += 2) server.readFile(offer(id));
        fails(offer(17));
    }
    SUBCASE("Accept") {
        fails(W().u8(2).u32(down).u32(0).u32(11).u32(5));
        fails(W().u8(2).u32(down).pad(12));
        fails(W().u8(2).u32(up).u32(0).u32(0).u32(5));
        server.readFile(W().u8(2).u32(down).u32(0).u32(0).u32(0xFFFFFFFF));
        CHECK(server.files().room(down) == 10);
        fails(W().u8(2).u32(down).u32(0).u32(0).u32(5));
    }
    SUBCASE("Data and end") {
        fails(W().u8(3).u32(up).pad(21));
        server.readFile(W().u8(3).u32(up).pad(20));
        fails(W().u8(3).u32(up).pad(1));
        fails(W().u8(3).u32(down).pad(1));
        fails(W().u8(5).u32(up));
    }
    SUBCASE("Received and saved") {
        fails(W().u8(4).u32(down).pad(8));
        server.readFile(W().u8(2).u32(down).u32(0).u32(2).u32(5));
        CHECK(server.files().room(down) == 5);
        CHECK(server.files().send(down, Bytes(5)));
        fails(W().u8(4).u32(down).u32(0).u32(8));
        fails(W().u8(4).u32(down).u32(0).u32(1));
        fails(W().u8(7).u32(down));
        fails(W().u8(7).u32(up));
    }
    SUBCASE("Messages that are not errors") {
        server.readFile(W().u8(8).u32(up));
        for (const std::uint8_t type : Bytes{3, 5, 6}) server.readFile(W().u8(type).u32(99).pad(20));
        for (const std::uint8_t type : Bytes{2, 4, 6, 7}) {
            server.readFile(W().u8(type).u32(98).u32(0).u32(0).u32(1));
        }
        server.readFile(W().u8(6).u32(up).u8(200));
        CHECK(server.stopped[up] == FileStop::Other);
    }
}

// --- Print jobs ---

namespace {

/** A printer for PDF files. */
Printer makePrinter() {
    Printer printer;
    printer.name = "Office \xC3\xBC";
    printer.pdf = printer.twoSides = true;
    printer.dpi = 600;
    printer.paperWidth = 2159;
    printer.paperHeight = 2794;
    return printer;
}

/**
 * Make a print job.
 * @param format  The format.
 */
FileInfo makeJob(PrintFormat format) {
    return {"", 100, 7, PrintJob{"http://a/b?c: \xC3\xBC", format, PrintSides::TwoShortEdge, false, 3}};
}

}  // namespace

TEST_CASE("The server knows the printer while printing is permitted") {
    Pair pair(Feature::Printing);
    CHECK(pair.server.printers.empty());
    CHECK(pair.server.files().offer(makeJob(PrintFormat::PageImages)) == 0);
    Printer printer = makePrinter();
    pair.client.channel.setPrinter(printer);
    pair.client.channel.setPrinter(printer);
    pair.exchange();
    REQUIRE(pair.server.printers.size() == 1);
    CHECK(pair.server.printers.back() == printer);

    pair.server.channel.permit(Feature::None);
    pair.exchange();
    printer.name = "secret";
    pair.client.channel.setPrinter(printer);
    CHECK_FALSE(pair.client.channel.hasOutput());
    pair.server.channel.permit(Feature::Printing);
    pair.exchange();
    REQUIRE(pair.server.printers.size() == 2);
    CHECK(pair.server.printers.back() == printer);

    // A change of the client sends its permission before its printer.
    pair.client.channel.permit(Feature::None);
    printer.name = std::string(300, 'a');
    printer.dpi = -5;
    printer.paperWidth = 1'000'000;
    pair.client.channel.setPrinter(printer);
    pair.client.channel.permit(Feature::Printing);
    pair.exchange();
    REQUIRE(pair.server.printers.size() == 3);
    CHECK(pair.server.printers.back().name == std::string(255, 'a'));
    CHECK(pair.server.printers.back().dpi == 0);
    CHECK(pair.server.printers.back().paperWidth == 65535);
}

TEST_CASE("A print job goes to the client with its settings") {
    Pair pair(kAll | Feature::Printing);
    pair.client.channel.setPrinter(makePrinter());
    pair.exchange();
    Side& client = pair.client;
    Side& server = pair.server;
    const FileInfo job = makeJob(PrintFormat::Pdf);

    SUBCASE("The steps are the same as for a file") {
        const FileId id = server.files().offer(job);
        REQUIRE(id != 0);
        pair.exchange();
        REQUIRE(client.offers.contains(id));
        CHECK(client.offers[id].print == job.print);
        CHECK(client.offers[id].name == "print.pdf");
        CHECK(client.offers[id].size == 100);
        CHECK(client.offers[id].modified == 7);
        REQUIRE(client.files().accept(id));
        pair.exchange();
        const Bytes data = makeFile(100);
        REQUIRE(server.files().send(id, data));
        REQUIRE(server.files().end(id));
        pair.exchange();
        CHECK(client.received[id] == data);
        REQUIRE(client.files().saved(id));
        pair.exchange();
        CHECK(server.saved == std::vector{id});
    }
    SUBCASE("The server does not send what the client cannot print") {
        CHECK(server.files().offer(makeJob(PrintFormat::Xps)) == 0);
        CHECK(server.files().offer(makeJob(PrintFormat::PageImages)) != 0);
        FileInfo copies = job;
        for (const int count : {0, 1000}) {
            copies.print->copies = count;
            CHECK(server.files().offer(copies) == 0);
        }
        CHECK(client.files().offer(job) == 0);
    }
    SUBCASE("Files and print jobs have different limits") {
        for (int i = 0; i < kMaxFileTransfers; ++i) CHECK(server.files().offer({"a", 1, 0}) != 0);
        for (int i = 0; i < kMaxFileTransfers; ++i) CHECK(server.files().offer(job) != 0);
        CHECK(server.files().offer({"a", 1, 0}) == 0);
        CHECK(server.files().offer(job) == 0);
        pair.exchange();
        CHECK(client.offers.size() == 8);
    }
    SUBCASE("The end of the permission stops only the print jobs") {
        const FileId file = server.files().offer({"a", 1, 0});
        const FileId print = server.files().offer(job);
        pair.exchange();
        server.channel.permit(kAll);
        pair.exchange();
        CHECK(client.stopped.contains(print));
        CHECK_FALSE(client.stopped.contains(file));
        CHECK(client.files().accept(file));
    }
}

TEST_CASE("The client examines a print job") {
    Side client(PeerSide::Client, Feature::Printing);
    client.channel.setPrinter(makePrinter());
    client.read(W().u8(0x53).u8(0).u16(5).u8(1).u32(0xFF).data());
    for (ByteWriter message; client.channel.take(message);) {}
    const auto offer = [](FileId id, std::uint8_t format, std::uint8_t sides, std::uint16_t copies) {
        return W().u8(8).u32(id).pad(16).u8(format).u8(sides).u8(1).u16(copies).text("\xFFt");
    };
    const auto refuses = [&](const ByteWriter& data) {
        client.readFile(data);
        ByteWriter answer;
        REQUIRE(client.channel.take(answer));
        CHECK(answer.data()[4] == 6);
    };
    client.readFile(offer(2, 1, 9, 1));  // Other sides are possible in a new version.
    REQUIRE(client.offers.contains(2));
    CHECK(client.offers[2].print->title == "\xEF\xBF\xBDt");
    CHECK(client.offers[2].print->sides == PrintSides::One);
    refuses(offer(4, 2, 0, 1));   // The client cannot print XPS.
    refuses(offer(4, 77, 0, 1));
    refuses(offer(4, 1, 0, 0));
    refuses(offer(4, 1, 0, 1000));
    CHECK(client.offers.size() == 1);
    CHECK_THROWS_AS(client.readFile(offer(2, 1, 0, 1)), ProtocolError);
    CHECK_THROWS_AS(client.readFile(W().u8(8).u32(4).pad(20)), ProtocolError);
    client.readFile(W().u8(1).u32(6).pad(16).text("a"));  // Files are not permitted.
    CHECK(client.offers.size() == 1);

    Side server(PeerSide::Server, Feature::Printing);
    server.read(W().u8(0x53).u8(4).u16(3).u8(1).u16(0).data());  // Not in use.
    server.read(W().u8(0x53).u8(0).u16(5).u8(1).u32(0xFF).data());
    CHECK_THROWS_AS(server.read(W().u8(0x53).u8(4).u16(7).u8(1).pad(6).data()), ProtocolError);
    server.readFile(offer(1, 0, 0, 1));
    CHECK(server.offers.empty());
}
