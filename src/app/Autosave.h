#pragma once
// Keeps a copy of unsaved work in the settings folder and offers it after a crash. The copy is
// removed when the program ends normally.
#include "api/Session.h"

#include <juce_events/juce_events.h>

namespace bitlody {

class Autosave final : private juce::Timer {
public:
    explicit Autosave(Session& session);
    ~Autosave() override;

    // Work left behind by a program that did not end normally; File() when there is none.
    static juce::File findAbandoned(const juce::File& settingsDir);
    // Loads the abandoned copy into the session as an unsaved song. The copy is removed.
    static Result<void> recover(Session& session, const juce::File& copy);

private:
    void timerCallback() override;
    Session& session_;
    juce::File file_;
    std::uint64_t savedRevision_ = 0;
    int ticks_ = 0;
};

}  // namespace bitlody
