// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/disk_stream.h"

#include <stdexcept>

#include "solidvnc/base/disk_file.h"

namespace solidvnc {
namespace {

/** Writes a new file. */
class DiskOutput final : public OutputStream {
public:
    /**
     * Make the file.
     * @param path  The path.
     */
    explicit DiskOutput(const std::string& path) {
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

/** Reads a file. */
class DiskInput final : public InputStream {
public:
    /**
     * Open the file.
     * @param path  The path.
     */
    explicit DiskInput(const std::string& path) {
        if (!file_.open(path, DiskFile::Mode::Read)) throw std::runtime_error("The program cannot open the file.");
    }

    std::size_t readSome(std::span<std::uint8_t> out) override {
        const auto count = file_.read(position_, out);
        if (!count) throw std::runtime_error("The program cannot read the file.");
        position_ += *count;
        return *count;
    }

private:
    DiskFile file_;
    std::uint64_t position_ = 0;
};

}  // namespace

std::unique_ptr<OutputStream> createDiskStream(const std::string& path) { return std::make_unique<DiskOutput>(path); }
std::unique_ptr<InputStream> openDiskStream(const std::string& path) { return std::make_unique<DiskInput>(path); }

}  // namespace solidvnc
