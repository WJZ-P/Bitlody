#pragma once
// One serial writer per window. Queued cleanup cannot race a late write or a shutdown.
#include "api/Session.h"
#include "engine/Background.h"

#include <atomic>
#include <cstdint>

namespace bitlody {

class Autosave final : private juce::Timer {
public:
    explicit Autosave(Session& session);
    ~Autosave() override;

private:
    void timerCallback() override;
    Session& session_;
    juce::String window_;
    juce::InterProcessLock lock_;
    std::atomic<std::uint64_t> savedRevision_{0};
    int ticks_ = 0;
    Connection changed_;
    engine::Background writer_{"Bitlody recovery", 1};
};

}  // namespace bitlody
