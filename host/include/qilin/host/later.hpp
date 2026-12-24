// Work the caller needn't wait for, in order, on a thread of its own: a picture encoded and written
// to a disk that takes its time (AVF_DUMP). Bounded: with `most` waiting, post waits for one to end.
// finish() before the program ends, as std::_Exit ends the thread with whatever it has.
#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace qilin::host {

class Later {
public:
    explicit Later(size_t most) : most_(most) {}
    ~Later() {
        {
            std::lock_guard lock(lock_);
            stop_ = true;
        }
        changed_.notify_all();
        if (thread_.joinable()) thread_.join();  // (once what was posted is done)
    }
    Later(const Later&) = delete;
    Later& operator=(const Later&) = delete;

    void post(std::function<void()> work) {
        if (!thread_.joinable()) {
            try {
                thread_ = std::thread([this] { run(); });
            } catch (const std::system_error&) {  // no thread to be had: here, then
                work();
                return;
            }
        }
        std::unique_lock lock(lock_);
        changed_.wait(lock, [this] { return work_.size() < most_; });
        work_.push_back(std::move(work));
        changed_.notify_all();
    }
    // Everything posted is done.
    void finish() {
        std::unique_lock lock(lock_);
        changed_.wait(lock, [this] { return work_.empty(); });
    }

private:
    void run() {
        std::unique_lock lock(lock_);
        for (;;) {
            changed_.wait(lock, [this] { return stop_ || !work_.empty(); });
            if (work_.empty()) return;
            const std::function<void()> work = std::move(work_.front());
            lock.unlock();
            work();
            lock.lock();
            work_.pop_front();  // (only now: finish waits for it)
            changed_.notify_all();
        }
    }
    size_t most_;
    std::mutex lock_;
    std::condition_variable changed_;
    std::deque<std::function<void()>> work_;
    bool stop_ = false;
    std::thread thread_;
};

}  // namespace qilin::host
