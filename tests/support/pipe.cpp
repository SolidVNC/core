// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "pipe.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>

namespace solidvnc::test {
namespace {

/** One direction of a pipe. */
class Direction {
public:
    /**
     * Wait for data and take it.
     * @param out  The destination.
     * @return The number of bytes, or 0 after close().
     */
    std::size_t take(std::span<std::uint8_t> out) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [this] { return closed_ || !bytes_.empty(); });
        const std::size_t count = std::min(out.size(), bytes_.size());
        const auto end = bytes_.begin() + static_cast<std::ptrdiff_t>(count);
        std::copy(bytes_.begin(), end, out.begin());
        bytes_.erase(bytes_.begin(), end);
        return count;
    }

    /**
     * Add data.
     * @param data  The bytes.
     */
    void add(std::span<const std::uint8_t> data) {
        const std::scoped_lock lock(mutex_);
        bytes_.insert(bytes_.end(), data.begin(), data.end());
        changed_.notify_all();
    }

    /** Tell the reader that there is no more data. */
    void close() {
        const std::scoped_lock lock(mutex_);
        closed_ = true;
        changed_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::uint8_t> bytes_;
    bool closed_ = false;
};

/** One end of a pipe. */
class PipeEnd final : public Stream {
public:
    /**
     * Make an end.
     * @param in   The direction to read.
     * @param out  The direction to write.
     */
    PipeEnd(std::shared_ptr<Direction> in, std::shared_ptr<Direction> out)
        : in_(std::move(in)), out_(std::move(out)) {}
    ~PipeEnd() override { shutdown(); }

    std::size_t readSome(std::span<std::uint8_t> out) override { return in_->take(out); }
    void write(std::span<const std::uint8_t> data) override { out_->add(data); }
    void shutdown() noexcept override {
        in_->close();
        out_->close();
    }

private:
    std::shared_ptr<Direction> in_;
    std::shared_ptr<Direction> out_;
};

}  // namespace

std::pair<std::unique_ptr<Stream>, std::unique_ptr<Stream>> makePipe() {
    const auto first = std::make_shared<Direction>();
    const auto second = std::make_shared<Direction>();
    return {std::make_unique<PipeEnd>(first, second), std::make_unique<PipeEnd>(second, first)};
}

}  // namespace solidvnc::test
