// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace solidvnc {

/**
 * Does tasks in its own thread, in the sequence of post(). Thus the data that
 * only the tasks use needs no lock.
 */
class TaskThread {
public:
    using Task = std::function<void()>;

    TaskThread() = default;
    ~TaskThread() { stop(); }
    TaskThread(const TaskThread&) = delete;
    TaskThread& operator=(const TaskThread&) = delete;

    /**
     * Start the thread.
     * @param pause  The thread calls this function before each task. The
     *               result is the longest time until the next call, or 0 to
     *               wait for a task.
     */
    void start(std::function<std::chrono::milliseconds()> pause = [] { return std::chrono::milliseconds(0); }) {
        thread_ = std::thread([this, pause = std::move(pause)] { run(pause); });
    }

    /**
     * Add a task. The function does not wait.
     * @param task  The task.
     */
    void post(Task task) {
        const std::scoped_lock lock(mutex_);
        tasks_.push_back(std::move(task));
        changed_.notify_one();
    }

    /** Do the tasks that are in the list, then end the thread. */
    void stop() {
        {
            const std::scoped_lock lock(mutex_);
            ending_ = true;
            changed_.notify_one();
        }
        if (thread_.joinable()) thread_.join();
    }

private:
    /**
     * Do the tasks until stop().
     * @param pause  Refer to start().
     */
    void run(const std::function<std::chrono::milliseconds()>& pause) {
        while (true) {
            const auto time = pause();
            std::unique_lock lock(mutex_);
            const auto ready = [this] { return !tasks_.empty() || ending_; };
            if (time.count() > 0) changed_.wait_for(lock, time, ready);
            else changed_.wait(lock, ready);
            if (tasks_.empty()) {
                if (ending_) return;
                continue;
            }
            const Task task = std::move(tasks_.front());
            tasks_.pop_front();
            lock.unlock();
            task();
        }
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<Task> tasks_;
    bool ending_ = false;
    std::thread thread_;
};

}  // namespace solidvnc
