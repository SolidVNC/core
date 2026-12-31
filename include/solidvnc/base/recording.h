// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <istream>
#include <memory>
#include <mutex>
#include <ostream>
#include <vector>

#include "solidvnc/base/stream.h"

namespace solidvnc {

/**
 * Sends the data of a different stream through, and writes a copy to a file.
 *
 * docs/recordings.md gives the file format. A recording contains all of the
 * session data, for example the picture and the typed keys. Keep it safe.
 */
class RecordingStream final : public Stream {
public:
    /**
     * Start a recording.
     * @param inner  The connection to record.
     * @param file   The destination. It must exist longer than the stream.
     */
    RecordingStream(std::unique_ptr<Stream> inner, std::ostream& file);

    std::size_t readSome(std::span<std::uint8_t> out) override;
    void write(std::span<const std::uint8_t> data) override;
    void shutdown() noexcept override { inner_->shutdown(); }

private:
    /**
     * Write one block to the file.
     * @param direction  'S' for server data or 'C' for client data.
     * @param data       The bytes.
     */
    void record(char direction, std::span<const std::uint8_t> data);

    std::unique_ptr<Stream> inner_;
    std::ostream& file_;
    std::mutex mutex_;
};

/** Gives the server data of a recording. It keeps the data that the client writes. */
class ReplayStream final : public Stream {
public:
    /**
     * Read a recording.
     * @param file  The recording.
     * @throws std::runtime_error  The file is not a correct recording.
     */
    explicit ReplayStream(std::istream& file);

    /**
     * Use server data from memory.
     * @param server  The server data.
     */
    explicit ReplayStream(std::vector<std::uint8_t> server) : server_(std::move(server)) {}

    std::size_t readSome(std::span<std::uint8_t> out) override;
    void write(std::span<const std::uint8_t> data) override;
    void shutdown() noexcept override {}

    /** Get the client data that the recording has. */
    const std::vector<std::uint8_t>& expected() const noexcept { return client_; }

    /** Get the data that the client wrote to this stream. */
    const std::vector<std::uint8_t>& written() const noexcept { return written_; }

private:
    std::vector<std::uint8_t> server_;
    std::vector<std::uint8_t> client_;
    std::vector<std::uint8_t> written_;
    std::size_t position_ = 0;
};

}  // namespace solidvnc
