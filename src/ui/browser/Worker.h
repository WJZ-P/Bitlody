#pragma once
// Threads of the browser, for reading disks: that can take minutes, so it must not hold up the two threads the window
// shares (UiContext::inBackground). `work` must not touch the song or any view; `done` follows on the message thread,
// unless the owner is gone by then.
#include "engine/Background.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <utility>

namespace bitlody::ui::browser {

class Worker {
public:
    Worker(juce::String name, int threads) : threads_(std::move(name), threads) {}

    void run(std::function<void()> work, std::function<void()> done, bool urgent = false) {
        threads_.add([work = std::move(work), done = std::move(done), alive = std::weak_ptr<int>(alive_)]() mutable {
            work();
            work = nullptr;
            juce::MessageManager::callAsync([done = std::move(done), alive = std::move(alive)] {
                if (!alive.expired()) done();
            });
        }, urgent);
    }
    bool busy() const { return threads_.busy(); }

private:
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    engine::Background threads_;                    // goes first and waits for what is running
};

}  // namespace bitlody::ui::browser
