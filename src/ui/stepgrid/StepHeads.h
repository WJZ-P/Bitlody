#pragma once
// The left side of the step grid: the light of every row (click mutes, Ctrl/Cmd+click plays it alone), position and
// level of the pads of a drum machine, and the name, which plays the row and selects it.
#include "ui/View.h"
#include "ui/controls/Scroll.h"
#include "ui/stepgrid/StepModel.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace bitlody::ui::stepgrid {

class StepHeads final : public View {
public:
    StepHeads(UiContext& context, StepModel& model, Scroller& scroll);
    ~StepHeads() override;

    int rowHeight = 38;
    std::function<void(int row, View& at, float x, float y)> onMenu;
    std::function<void(int row)> onRename;                      // double click

    static int widthFor(const StepRows& rows, int available);   // melodic rows need less room than pads with knobs
    void rebuild();                                             // other rows, or another height of them
    void showDrop(int row);                                     // a sample would land here; -1: nowhere

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override { rebuild(); }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    class Head;
    void readPads();
    StepModel& model_;
    Scroller& scroll_;
    View strip_{ui};                                            // holds the heads and moves with the scroller
    std::vector<std::unique_ptr<Head>> heads_;
    const void* padState_ = nullptr;                            // of the drum machine that the knobs show
    int drop_ = -1;
};

}  // namespace bitlody::ui::stepgrid
