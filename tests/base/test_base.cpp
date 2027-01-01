// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/endpoint.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/fair_mutex.h"
#include "solidvnc/base/framebuffer.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/base/text.h"

using namespace solidvnc;

namespace {

/** Gives the numbers 0, 1, 2 and so on, in small parts. */
class CountingStream final : public InputStream {
public:
    /**
     * Make a stream.
     * @param size  The total number of bytes.
     * @param part  The maximum number of bytes for one read.
     */
    CountingStream(std::size_t size, std::size_t part) : left_(size), part_(part) {}

    std::size_t readSome(std::span<std::uint8_t> out) override {
        const std::size_t count = std::min({out.size(), left_, part_});
        for (std::size_t i = 0; i < count; ++i) out[i] = next_++;
        left_ -= count;
        return count;
    }

private:
    std::size_t left_;
    std::size_t part_;
    std::uint8_t next_ = 0;
};

}  // namespace

TEST_CASE("ByteReader joins small parts and reads big-endian values") {
    CountingStream source(1000, 3);
    ByteReader reader(source, 16);
    CHECK(reader.u8() == 0);
    CHECK(reader.u16() == 0x0102);
    CHECK(reader.u32() == 0x03040506);
    reader.skip(100);
    CHECK(reader.u8() == 107);
    std::array<std::uint8_t, 100> block{};
    reader.read(block);
    CHECK(block.front() == 108);
    CHECK(block.back() == 207);
    CHECK(*reader.take(16) == 208);
    CHECK_THROWS_AS(reader.take(17), std::length_error);
}

TEST_CASE("ByteReader reports the end of the stream and long strings") {
    CountingStream source(5, 5);
    ByteReader reader(source);
    CHECK_THROWS_AS(reader.string(6, 5, "x"), LimitError);
    CHECK(reader.string(2, 5, "x") == std::string("\0\1", 2));
    CHECK_THROWS_AS(reader.take(4), ServerClosedError);
}

TEST_CASE("Framebuffer keeps pixels after a resize") {
    Framebuffer picture;
    picture.resize({4, 3});
    picture.fill({1, 1, 2, 1}, 0x123456);
    picture.resize({3, 5});
    CHECK(picture.row(1)[0] == 0);
    CHECK(picture.row(1)[1] == 0x123456);
    CHECK(picture.row(1)[2] == 0x123456);
    CHECK(picture.row(4)[2] == 0);
}

TEST_CASE("Framebuffer copies areas that overlap") {
    // Compare each direction with a copy through a second picture.
    for (const Point move : {Point{1, 1}, Point{-1, -1}, Point{1, -1}, Point{-1, 1}, Point{2, 0},
                             Point{-2, 0}, Point{0, 0}}) {
        Framebuffer picture;
        picture.resize({10, 10});
        for (int i = 0; i < 100; ++i) picture.row(0)[i] = static_cast<Pixel>(i);
        Framebuffer expected = picture;
        const Rect target{2 + move.x, 2 + move.y, 6, 6};
        for (int y = 0; y < 6; ++y) {
            for (int x = 0; x < 6; ++x) {
                expected.row(target.y + y)[target.x + x] = picture.row(2 + y)[2 + x];
            }
        }
        picture.copy(target, {2, 2});
        CHECK(std::equal(picture.row(0), picture.row(10), expected.row(0)));
    }
}

TEST_CASE("Rect::fitsIn refuses areas that are not in the picture") {
    CHECK(Rect{0, 0, 10, 10}.fitsIn({10, 10}));
    CHECK(Rect{10, 10, 0, 0}.fitsIn({10, 10}));
    CHECK_FALSE(Rect{1, 0, 10, 10}.fitsIn({10, 10}));
    CHECK_FALSE(Rect{0, 65535, 1, 65535}.fitsIn({10, 10}));
    CHECK_FALSE(Rect{-1, 0, 1, 1}.fitsIn({10, 10}));
}

TEST_CASE("Text changes between Latin-1 and UTF-8") {
    CHECK(latin1ToUtf8("a\xE9\xFF") == "a\xC3\xA9\xC3\xBF");
    CHECK(utf8ToLatin1("a\xC3\xA9") == "a\xE9");
    CHECK(utf8ToLatin1("\xE2\x82\xAC") == "?");          // The euro sign.
    CHECK(utf8ToLatin1("\xF0\x9F\x98\x80!") == "?!");    // An emoji.
    CHECK(utf8ToLatin1("\xC3") == "?");                  // An incomplete character.
    CHECK(utf8ToLatin1("\xFFz") == "?z");
    std::string secret = "secret";
    wipe(secret);
    CHECK(secret.empty());
}

TEST_CASE("parseEndpoint reads the usual VNC addresses") {
    CHECK(parseEndpoint("pc") == Endpoint{"pc", 5900});
    CHECK(parseEndpoint(" pc:1 ") == Endpoint{"pc", 5901});
    CHECK(parseEndpoint("pc:99") == Endpoint{"pc", 5999});
    CHECK(parseEndpoint("pc:5902") == Endpoint{"pc", 5902});
    CHECK(parseEndpoint("pc::80") == Endpoint{"pc", 80});
    CHECK(parseEndpoint("") == Endpoint{"localhost", 5900});
    CHECK(parseEndpoint(":2") == Endpoint{"localhost", 5902});
    CHECK(parseEndpoint("[fe80::1]:1") == Endpoint{"fe80::1", 5901});
    CHECK(parseEndpoint("[::1]::7000") == Endpoint{"::1", 7000});
    CHECK(parseEndpoint("::1") == Endpoint{"::1", 5900});
    CHECK(parseEndpoint("2001:db8::5") == Endpoint{"2001:db8::5", 5900});
    for (const char* bad : {"pc:", "pc:x", "pc:70000", "pc::0", "pc:-1", "[::1", "[::1]x"}) {
        CAPTURE(bad);
        CHECK_THROWS_AS(parseEndpoint(bad), std::invalid_argument);
    }
}

TEST_CASE("A recording gives the same data again") {
    std::stringstream file;
    {
        auto inner = std::make_unique<ReplayStream>(std::vector<std::uint8_t>{1, 2, 3});
        RecordingStream stream(std::move(inner), file);
        std::array<std::uint8_t, 2> part{};
        CHECK(stream.readSome(part) == 2);
        stream.write(std::array<std::uint8_t, 1>{9});
        CHECK(stream.readSome(part) == 1);
        CHECK(stream.readSome(part) == 0);
    }
    ReplayStream replay(file);
    std::array<std::uint8_t, 8> all{};
    CHECK(replay.readSome(all) == 3);
    CHECK(all[2] == 3);
    CHECK(replay.expected() == std::vector<std::uint8_t>{9});

    std::stringstream bad("SVNCREC1S\xFF\xFF\xFF\xFF");
    CHECK_THROWS_AS(ReplayStream{bad}, std::runtime_error);
    std::stringstream wrong("something else");
    CHECK_THROWS_AS(ReplayStream{wrong}, std::runtime_error);
}

TEST_CASE("A fair lock goes to all of the threads") {
    FairMutex mutex;
    int count = 0;
    SUBCASE("Also if a thread locks again immediately") {
        bool ready = false;
        std::thread busy([&] {
            for (bool stop = false; !stop;) {
                const std::scoped_lock lock(mutex);
                ++count;
                stop = ready;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        // With std::mutex, this loop can need some minutes.
        for (int last = -1, i = 0; i < 100; ++i) {
            const std::scoped_lock lock(mutex);
            CHECK(count >= last);
            last = count;
        }
        {
            const std::scoped_lock lock(mutex);
            ready = true;
        }
        busy.join();
    }
    SUBCASE("Only one thread has the lock") {
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([&] {
                for (int j = 0; j < 2000; ++j) {
                    const std::scoped_lock lock(mutex);
                    ++count;
                }
            });
        }
        for (std::thread& thread : threads) thread.join();
        CHECK(count == 8000);
    }
}
