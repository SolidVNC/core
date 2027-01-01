// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Files in memory for the tests of the recordings.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <stdexcept>
#include <vector>

#include "solidvnc/base/stream.h"
#include "solidvnc/record/player.h"

namespace solidvnc::test {

using Bytes = std::vector<std::uint8_t>;

/** A file in memory. */
class MemoryFile final : public OutputStream {
public:
    /**
     * Make a file.
     * @param data   The contents. They must exist longer than the file.
     * @param limit  The size of the disk.
     */
    explicit MemoryFile(Bytes& data, std::size_t limit = SIZE_MAX) : data_(data), limit_(limit) {}

    void write(std::span<const std::uint8_t> data) override {
        if (data_.size() + data.size() > limit_) throw std::runtime_error("The disk is full.");
        data_.insert(data_.end(), data.begin(), data.end());
    }

private:
    Bytes& data_;
    std::size_t limit_;
};

/** A source in memory. */
class MemorySource final : public record::Source {
public:
    /**
     * Make a source.
     * @param data  The contents.
     */
    explicit MemorySource(Bytes data) : data_(std::move(data)) {}

    std::uint64_t size() override { return data_.size(); }
    void read(std::uint64_t position, std::span<std::uint8_t> out) override {
        if (position + out.size() > data_.size()) std::abort();
        std::copy_n(data_.begin() + static_cast<std::ptrdiff_t>(position), out.size(), out.begin());
    }

private:
    Bytes data_;
};

}  // namespace solidvnc::test
