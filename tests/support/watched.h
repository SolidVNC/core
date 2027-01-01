// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>

namespace solidvnc::test {

/** Tells a test when something changed in a different thread. */
class Watched {
public:
    /**
     * Change values, then wake the test.
     * @param action  The function that changes the values.
     */
    template <class Action>
    void change(Action action) {
        {
            const std::scoped_lock lock(mutex_);
            action();
        }
        changed_.notify_all();
    }

    /**
     * Wait until a condition is true.
     * @param condition  The condition.
     * @return False if this uses too much time.
     */
    bool waitFor(const std::function<bool()>& condition) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(20), condition);
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
};

}  // namespace solidvnc::test
