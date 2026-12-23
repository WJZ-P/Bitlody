#pragma once
// Which edits of AIs are still in the song, so that only those offer to be taken back. An edit is gone when it was
// undone or when a later step has taken it back; only the history command knows the second case.
#include "core/Document.h"
#include "core/Signal.h"
#include "ui/UiContext.h"

#include <juce_events/juce_events.h>

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

class LiveEdits final : private juce::Timer {
public:
    explicit LiveEdits(UiContext& ui);
    ~LiveEdits() override { stopTimer(); }

    bool has(std::uint64_t historyEntry) const { return entries_.count(historyEntry) > 0; }
    bool hasTurn(const std::string& turn) const { return turns_.count(turn) > 0; }       // "u3"; any edit of it
    void refresh();                                 // right now; otherwise shortly after the song has changed
    Signal<> changed;

private:
    void timerCallback() override { refresh(); }

    UiContext& ui_;
    std::set<std::uint64_t> entries_;
    std::set<std::string> turns_;
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui::ai
