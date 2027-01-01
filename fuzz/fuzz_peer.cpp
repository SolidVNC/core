// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for the messages of the channel between two SolidVNC computers.
// The other fuzz tests do not get to this channel, because it needs encryption.
#include <cstdint>
#include <cstdlib>
#include <span>
#include <vector>

#include "peer_channel.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/recording.h"

using namespace solidvnc;

namespace {

/** A program that accepts some files and sends files and print jobs. */
class Program : public PeerListener {
public:
    void onFeaturesChanged() override { files->offer({"file", 100000, 0}); }
    void onPrinterChanged(const Printer& printer) override {
        for (const PrintFormat format : {PrintFormat::PageImages, PrintFormat::Pdf}) {
            files->offer({"", 50000, 0, PrintJob{printer.name, format}});
        }
    }
    void onFileOffered(FileId id, const FileInfo& info) override {
        // The program uses the name for a path on the disk.
        if (!isSafeFileName(info.name)) std::abort();
        files->accept(id, info.size % 100, 5000);
    }
    void onFileAccepted(FileId id, std::uint64_t) override { sendMore(id); }
    void onFileData(FileId id, std::span<const std::uint8_t> data) override {
        received_ += data.size();
        files->confirm(id, received_);
    }
    void onFileConfirmed(FileId id, std::uint64_t) override { sendMore(id); }
    void onFileEnded(FileId id) override { files->saved(id); }

    PeerFiles* files = nullptr;

private:
    /**
     * Send as much as the other side permits.
     * @param id  The transfer.
     */
    void sendMore(FileId id) {
        static const std::vector<std::uint8_t> kData(100000);
        files->send(id, std::span(kData).first(files->room(id)));
        files->end(id);
    }

    std::uint64_t received_ = 0;
};

}  // namespace

/**
 * Do one test.
 * @param data  The side (1 byte), and then the messages of the other computer.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) return 0;
    Program program;
    rfb::PeerChannel channel(data[0] % 2 == 0 ? rfb::PeerSide::Server : rfb::PeerSide::Client,
                             rfb::kPeerFeatures, program, [] {});
    program.files = &channel.files();
    Printer printer;
    printer.name = "printer";
    printer.pdf = true;
    channel.setPrinter(printer);
    ReplayStream stream(std::vector<std::uint8_t>(data + 1, data + size));
    ByteReader reader(stream);
    try {
        for (;;) {
            channel.read(reader);
            for (ByteWriter message; channel.take(message);) {}
        }
    } catch (const Error&) {
        // The data has an error or an end.
    }
    return 0;
}
