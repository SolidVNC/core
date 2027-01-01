// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the time to send files from a client to a server on one computer,
// with the encryption and the disk. Refer to docs/benchmarks.md.
//
//   bench_files [ROUNDS]
#include <cstdio>
#include <cstdlib>
#include <string>

#include "file_link.h"
#include "loads.h"
#include "solidvnc/base/files.h"
#include "temporary_directory.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/** Some files of the same size. */
struct FileLoad {
    const char* name;
    int count;
    std::size_t size;
};

/**
 * Print the speed for a load.
 * @param load    The load.
 * @param rounds  The number of rounds.
 */
void measure(const FileLoad& load, int rounds) {
    const TemporaryDirectory source("bench-source");
    for (int i = 0; i < load.count; ++i) writeFile(source.file(std::to_string(i)), std::string(load.size, 'x'));
    const TemporaryDirectory unused("bench-unused");
    const double time = fastest(rounds, [&] {
        const TemporaryDirectory target("bench-target");
        Side<ClientEvents> client(std::make_unique<LocalFiles>(unused.path), "server");
        Side<ServerEvents> server(std::make_unique<LocalFiles>(target.path), "client");
        Link link(client, server);
        client.send(source.path);
        if (!client.waitFor(static_cast<std::size_t>(load.count), TransferStep::Done)) std::abort();
    });
    const double bytes = static_cast<double>(load.size) * load.count;
    std::printf("%-20s %8.0f ms %8.1f MB/s\n", load.name, time, bytes / time / 1000);
}

}  // namespace

/**
 * Start the program.
 * @param argc  The number of arguments.
 * @param argv  The arguments.
 */
int main(int argc, char** argv) {
    const int rounds = argc > 1 ? std::atoi(argv[1]) : 3;
    for (const FileLoad& load : {FileLoad{"1 file, 500 MB", 1, 500'000'000}, FileLoad{"4 files, 100 MB", 4, 100'000'000},
                                 FileLoad{"900 files, 4 KB", 900, 4096}}) {
        measure(load, rounds);
    }
}
