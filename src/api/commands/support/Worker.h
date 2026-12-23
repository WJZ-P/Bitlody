#pragma once
// Work that takes longer than a few milliseconds and must not hold up the message thread: rendering
// pictures, measuring audio, encoding files, searching folders.
//
//     memory->worker().run([result, audio] { *result = dsp::analyse(*audio); }, [result, done] { done(...); });
//
// `work` runs on a background thread and must not touch the song or the session; give it copies or
// snapshots. `done` runs afterwards on the message thread, unless the session was closed in the meantime.
#include "engine/Background.h"

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

namespace bitlody::cmd {

class Worker {
public:
    void run(std::function<void()> work, std::function<void()> done) {
        jobs_.add([work = std::move(work), done = std::move(done), alive = std::weak_ptr<int>(alive_)]() mutable {
            work();
            work = nullptr;
            juce::MessageManager::callAsync([done = std::move(done), alive = std::move(alive)] {
                if (!alive.expired()) done();
            });
        });
    }

private:
    static int threads() { return std::clamp(juce::SystemStats::getNumPhysicalCpus() / 2, 2, 6); }     // leave the rest to playback
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    engine::Background jobs_{"commands", threads()};    // goes first and waits for what is running
};

}  // namespace bitlody::cmd
