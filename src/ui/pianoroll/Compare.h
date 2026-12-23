#pragma once
// Hearing what an AI proposes before deciding: puts the proposal into the song for as long as the user listens, and
// takes it out again. Going back and forth while the song plays compares before and after without a gap.
//
// Nothing of this ends up in the history. It is over when the transport stops, when the proposal is decided or
// changes, or with end(). What was edited meanwhile, by whomever, is kept.
#include "core/Model.h"
#include "ui/UiContext.h"

#include <string>

namespace bitlody::ui::roll {

class Compare {
public:
    explicit Compare(UiContext& context) : ui_(context) {}
    ~Compare() { end(); }
    Compare(const Compare&) = delete;
    Compare& operator=(const Compare&) = delete;

    // The other one of the two. Starts to play at `from` when nothing plays.
    void toggle(Tick from);
    void end();
    void decided();                                     // the proposal was accepted or rejected somewhere else
    void abandon() noexcept;                            // another song was opened

    bool isActive() const noexcept { return active_; }
    bool isAfter() const noexcept { return applied_ != nullptr; }       // the proposal is what sounds now
    bool isSwitching() const noexcept { return switching_; }            // the change that is being told right now is part of this
    void tick();                                        // every frame

private:
    void apply();
    void revert();
    UiContext& ui_;
    bool active_ = false, switching_ = false, started_ = false;
    ProjectPtr before_, applied_;
    std::string proposal_;                              // its id
};

}  // namespace bitlody::ui::roll
