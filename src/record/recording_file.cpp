// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/record/recording_file.h"

#include <stdexcept>

#include "solidvnc/base/disk_file.h"

namespace solidvnc::record {
namespace {

/** A recording that the recorder writes. */
class RecordingWriter final : public OutputStream {
public:
    /**
     * Make the file.
     * @param path  The path.
     */
    explicit RecordingWriter(const std::string& path) {
        if (diskEntry(path, false).type != DiskEntryType::None) {
            throw std::runtime_error("There is a file with this name.");
        }
        if (!file_.open(path, DiskFile::Mode::Append, FileAccess::Owner)) fail("The program cannot make the file.");
        // A different program could make the file after the check.
        if (file_.size() != 0) throw std::runtime_error("There is a file with this name.");
    }

    void write(std::span<const std::uint8_t> data) override {
        if (!file_.append(data)) fail("The program cannot write to the file.");
    }

private:
    /**
     * Tell about a failure of the file.
     * @param message  The message, if the disk is not full.
     */
    [[noreturn]] void fail(const char* message) const {
        throw std::runtime_error(file_.failedForSpace() ? "The disk is full." : message);
    }

    DiskFile file_;
};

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
    return std::make_unique<RecordingWriter>(path);
}

std::unique_ptr<Source> openRecording(const std::string& path) { return std::make_unique<RecordingReader>(path); }

}  // namespace solidvnc::record
