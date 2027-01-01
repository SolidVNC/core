// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace solidvnc {

/**
 * A lock that the threads get in the sequence of their requests.
 *
 * A thread that sends a file locks a connection again immediately after each
 * part. With std::mutex, a key or a mouse message can then wait for the full
 * file. With this lock, it waits for one part.
 */
class FairMutex {
public:
    /** Wait until all threads that came before are ready, and get the lock. */
    void lock() {
        std::unique_lock guard(mutex_);
        const std::uint32_t ticket = next_++;
        changed_.wait(guard, [&] { return ticket == current_; });
    }

    /** Give the lock to the next thread. */
    void unlock() {
        {
            const std::scoped_lock guard(mutex_);
            ++current_;
            if (current_ == next_) return;
        }
        changed_.notify_all();
    }

private:
    std::mutex mutex_;  ///< Protects the values below.
    std::condition_variable changed_;
    std::uint32_t next_ = 0;
    std::uint32_t current_ = 0;
};

}  // namespace solidvnc
