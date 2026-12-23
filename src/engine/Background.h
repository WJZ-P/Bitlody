#pragma once
// A few low-priority threads that work through a list of jobs: decoding, stretching, loading samples.
// Never used by the audio thread. The threads start with the first job, so an idle Background is free.
#include <juce_core/juce_core.h>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace bitlody::engine {

class Background {
public:
    explicit Background(juce::String name, int threads, juce::Thread::Priority priority = juce::Thread::Priority::low) : name_(std::move(name)), most_(std::max(1, threads)), priority_(priority) {}

    // Waits for the jobs that are running and drops the rest. Jobs that take long should watch a flag of
    // their owner, set before this.
    ~Background() {
        {
            const std::lock_guard lock(mutex_);
            stopping_ = true;
            jobs_.clear();
        }
        wake_.notify_all();
        for (auto& w : workers_) w->stopThread(-1);
    }

    // Any thread. `urgent` jobs overtake the waiting ones.
    void add(std::function<void()> job, bool urgent = false) {
        {
            const std::lock_guard lock(mutex_);
            if (stopping_) return;
            if (urgent) jobs_.push_front(std::move(job));
            else jobs_.push_back(std::move(job));
            if (static_cast<int>(jobs_.size()) > idle_ && static_cast<int>(workers_.size()) < most_) {
                workers_.push_back(std::make_unique<Worker>(*this));
                workers_.back()->startThread(priority_);
            }
        }
        wake_.notify_one();
    }

    // Blocks until there is nothing left to do. Not from inside a job.
    void wait() {
        std::unique_lock lock(mutex_);
        done_.wait(lock, [this] { return jobs_.empty() && running_ == 0; });
    }

    bool busy() const {
        const std::lock_guard lock(mutex_);
        return !jobs_.empty() || running_ > 0;
    }

private:
    class Worker final : public juce::Thread {
    public:
        explicit Worker(Background& owner) : Thread(owner.name_), owner_(owner) {}
        ~Worker() override { stopThread(-1); }
        void run() override { owner_.work(); }

    private:
        Background& owner_;
    };

    void work() {
        std::unique_lock lock(mutex_);
        for (;;) {
            ++idle_;
            wake_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
            --idle_;
            if (stopping_) return;
            auto job = std::move(jobs_.front());
            jobs_.pop_front();
            ++running_;
            lock.unlock();
            job();
            job = nullptr;      // what it captured is released before the job counts as done
            lock.lock();
            if (--running_ == 0 && jobs_.empty()) done_.notify_all();
        }
    }

    const juce::String name_;
    const int most_;
    const juce::Thread::Priority priority_;
    mutable std::mutex mutex_;
    std::condition_variable wake_, done_;
    std::deque<std::function<void()>> jobs_;
    std::vector<std::unique_ptr<Worker>> workers_;
    int idle_ = 0, running_ = 0;
    bool stopping_ = false;
};

}  // namespace bitlody::engine
