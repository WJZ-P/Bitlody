#pragma once
// A thread that works for an object of the message thread and reports back to it. When the Background goes away,
// nothing that was reported is delivered any more, so callbacks can use the object that owns it without care.
//
//     work_.start([this](const Background& me) { const auto text = readSomething(); me.post([this, text] { show(text); }); });
#include <juce_events/juce_events.h>

#include <atomic>
#include <functional>
#include <memory>
#include <thread>
#include <utility>

namespace bitlody::assistant {

class Background {
public:
    using Job = std::function<void(const Background&)>;
    Background() = default;
    ~Background() { finish(); }
    Background(const Background&) = delete;
    Background& operator=(const Background&) = delete;

    // ---- Message thread
    // One job at a time: starting another one ends the first. `interrupt` makes a job give up that waits for something;
    // it runs on the message thread while the job is still working.
    void start(Job job, std::function<void()> interrupt = {}) {
        finish();
        stopping_ = false;
        alive_ = std::make_shared<bool>(true);
        reporting_ = alive_;
        interrupt_ = std::move(interrupt);
        thread_ = std::thread([this, job = std::move(job)] { job(*this); });
    }
    void finish() {
        alive_.reset();
        stopping_ = true;
        if (interrupt_) interrupt_();
        if (thread_.joinable()) thread_.join();
        interrupt_ = nullptr;
    }

    // ---- The thread of the job
    bool stopping() const noexcept { return stopping_; }
    // Runs `fn` on the message thread, in the order of the calls.
    void post(std::function<void()> fn) const {
        juce::MessageManager::callAsync([alive = reporting_, fn = std::move(fn)] {
            if (alive.lock()) fn();
        });
    }

private:
    std::shared_ptr<bool> alive_;           // message thread only
    std::weak_ptr<bool> reporting_;         // the same for the job; does not change while it runs
    std::function<void()> interrupt_;
    std::atomic<bool> stopping_{false};
    std::thread thread_;
};

}  // namespace bitlody::assistant
