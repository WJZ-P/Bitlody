#pragma once
// The lane below the steps: one bar for every lit step of the selected row, as high as its velocity, its chance or the
// number of repeats.
//
//   drag           sets the bars under the pointer; with a selection only the selected steps
//   Ctrl/Cmd+drag  all get the value of the first one
//   Alt+drag       a straight line from where it began; Alt+click puts one back to its standard value
#include "ui/DragGesture.h"
#include "ui/View.h"
#include "ui/stepgrid/StepModel.h"

#include <array>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::stepgrid {

class StepLane final : public View {
public:
    StepLane(UiContext& context, StepModel& model);

    float left = 6.0f;                                  // where the first column begins, the same as in the cells above
    std::function<void(float x, float y)> onMenu;
    void letGo();                                       // see StepCells
    bool cancelDrag();

    std::string hintText() override;
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    RectF plot() const noexcept { return {0.0f, 6.0f, area().w, area().h - 10.0f}; }
    float heightOf(int value) const noexcept;           // 0..1
    int valueAt(float y) const noexcept;
    int columnAt(float x) const noexcept { return model_.pager.columnAt(x - left); }
    void drawTo(float x, float y);
    void line();
    void apply(int from, int to, const std::function<int(int column)>& value, bool fromStart);
    void showNumber(int column, int value);
    void end();

    StepModel& model_;
    DragGesture drag_;
    bool dragging_ = false, resets_ = false;
    float lastX_ = 0.0f, lastY_ = 0.0f;
    Cow<MidiContent> content_;                          // when the drag began
    int over_ = -1;

    // Bars glide to their value. One spring for each column on screen.
    std::vector<Spring> heights_;
    int firstShown_ = 0, rowShown_ = -1;
    steps::Value valueShown_ = steps::Value::velocity;
    float notches_ = 0.0f;
    double wheelUntil_ = 0.0;
};

}  // namespace bitlody::ui::stepgrid
