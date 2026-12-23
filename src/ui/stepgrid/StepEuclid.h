#pragma once
// A small box for Euclidean rhythms: three knobs and the figure as a ring. The row in the grid follows at once, and
// everything that is tried while the box is open is a single step for undo.
#include "ui/View.h"
#include "ui/controls/Value.h"
#include "ui/stepgrid/StepModel.h"

#include <string>
#include <vector>

namespace bitlody::ui::stepgrid {

class StepEuclid final : public View {
public:
    // panel: owns the model. The box may outlive it for a moment and then does nothing any more.
    StepEuclid(View& panel, StepModel& model, int row);
    ~StepEuclid() override;

    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    void apply();
    bool isAlive() const { return panel_ != nullptr && model_.clip() != nullptr && model_.clip()->id == clip_; }
    juce::Component::SafePointer<View> panel_;
    StepModel& model_;
    const ClipId clip_;
    const int pitch_, color_;
    const std::string name_, key_;
    steps::Euclid figure_;
    std::vector<bool> hits_;
    std::vector<Spring> lit_;
    Knob count_, length_, turn_;
};

}  // namespace bitlody::ui::stepgrid
