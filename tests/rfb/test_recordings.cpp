// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "fake_server.h"
#include "screens.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/** Calculates the check value of the picture at each update. */
class LastPicture final : public EventLog {
public:
    void onUpdate(const Framebuffer& picture, const std::vector<Rect>&) override {
        ++updates;
        sum = checksum(picture);
    }
    std::uint64_t sum = 0;
};

}  // namespace

// tests/interop/run.sh makes the list. Each line has the name, the number of
// updates, the check value of the last picture and the encodings.
TEST_CASE("Recordings of real servers give the correct pictures") {
    // Use the variable when the test runs on a different computer than the build.
    const char* other = std::getenv("SOLIDVNC_TEST_DATA");
    const std::string directory = std::string(other != nullptr ? other : TEST_DATA_DIR) + "/";
    std::ifstream list(directory + "recordings.txt");
    REQUIRE(list);
    int count = 0;
    for (std::string line; std::getline(list, line); ++count) {
        std::istringstream fields(line);
        std::string name;
        int updates = 0;
        std::uint64_t sum = 0;
        fields >> name >> updates >> std::hex >> sum >> std::dec;
        rfb::ClientOptions options;
        // The word "default" is not a number, thus the list stays empty.
        for (std::int32_t number = 0; fields >> number;) options.encodings.push_back(number);
        options.compressionMemory = 0;  // The recordings are older than zstd.
        CAPTURE(name);
        std::ifstream file(directory + name, std::ios::binary);
        REQUIRE(file);
        auto stream = std::make_unique<ReplayStream>(file);
        const ReplayStream& replay = *stream;
        LastPicture log;
        log.password = "test1234";
        rfb::ClientSession session(std::move(stream), log, options);
        const SessionResult result = session.run();
        CHECK_MESSAGE(result.reason == EndReason::ServerClosed, result.message);
        CHECK(log.updates == updates);
        CHECK(log.sum == sum);
        // The client must also write the same data as in the recording.
        const auto& expected = replay.expected();
        REQUIRE(replay.written().size() >= expected.size());
        CHECK(std::equal(expected.begin(), expected.end(), replay.written().begin()));
    }
    CHECK(count > 0);
}
