#pragma once
// A small box for putting steps on the grid: how far they go there, and how much every second one is late. The pattern
// follows at once, and everything that is tried while the box is open is a single step for undo.
#include "ui/View.h"
#include "ui/controls/Value.h"
#include "ui/stepgrid/StepModel.h"

#include <string>
#include <vector>

namespace bitlody::ui::stepgrid {

class StepQuantize final : public View {
public:
    // panel: owns the model. The box may outlive it for a moment and then does nothing any more.
    StepQuantize(View& panel, StepModel& model);
    ~StepQuantize() override;

    void draw(Canvas& c) override;

private:
    void apply();
    juce::Component::SafePointer<View> panel_;
    StepModel& model_;
    const ClipId clip_;
    const Cow<MidiContent> before_;                             // as the notes were when the box was opened
    std::vector<NoteId> notes_;                                 // the selected ones, or all that are steps
    const std::string key_;
    Knob strength_, swing_;
};

}  // namespace bitlody::ui::stepgrid
