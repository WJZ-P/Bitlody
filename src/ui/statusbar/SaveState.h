#pragma once
// Is the work safe? Follows the song file and the copies that the autosave (app/Autosave.h) leaves in the settings
// folder. The autosave tells nobody when it has written, so its folder is looked at, in the background and only while
// there are changes it has not written yet.
#include "core/Signal.h"
#include "ui/UiContext.h"

#include <juce_core/juce_core.h>

#include <memory>
#include <optional>
#include <vector>

namespace bitlody::ui::statusbar {

class SaveState {
public:
    enum class State {
        fresh,          // a new song without any work in it
        saved,          // the file is up to date
        kept,           // the autosave has everything
        changed         // the last changes are nowhere but in memory
    };
    explicit SaveState(UiContext& context);

    State state() const;
    juce::Time keptAt() const noexcept { return keptAt_; }      // of the last copy of this song
    void poll();                                                // a few times per second
    Signal<> changed;

private:
    UiContext& ui_;
    juce::Time changedAt_, keptAt_, lookedAt_;
    bool looking_ = false;
    int song_ = 0;                                              // counts the songs that were opened: answers about older ones are dropped
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    std::vector<Connection> connections_;
};

// The newest copy in `folder` that was written at or after `since` and belongs to the song whose audio is in `media`.
std::optional<juce::Time> findCopy(const juce::File& folder, juce::Time since, const std::string& media);

}  // namespace bitlody::ui::statusbar
