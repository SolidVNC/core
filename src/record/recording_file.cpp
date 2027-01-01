// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/record/recording_file.h"

#include <stdexcept>

#include "solidvnc/base/disk_file.h"
#include "solidvnc/base/disk_stream.h"

namespace solidvnc::record {
namespace {

/** A recording that the player reads. */
class RecordingReader final : public Source {
public:
    /**
     * Open the file.
     * @param path  The path.
     */
    explicit RecordingReader(const std::string& path) {
        if (!file_.open(path, DiskFile::Mode::Read)) throw std::runtime_error("The program cannot open the file.");
    }

    std::uint64_t size() override { return file_.size(); }

    void read(std::uint64_t position, std::span<std::uint8_t> out) override {
        while (!out.empty()) {
            const auto count = file_.read(position, out);
            if (!count || *count == 0) throw std::runtime_error("The program cannot read the file.");
            position += *count;
            out = out.subspan(*count);
        }
    }

private:
    DiskFile file_;
};

}  // namespace

std::unique_ptr<OutputStream> createRecording(const std::string& path) {
    return createDiskStream(path);
}

std::unique_ptr<Source> openRecording(const std::string& path) { return std::make_unique<RecordingReader>(path); }

}  // namespace solidvnc::record
