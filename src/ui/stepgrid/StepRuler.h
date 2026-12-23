#pragma once
// The strip above the steps: numbers of the beats, the light of the playhead, and on the left one little bar for each
// page of a long pattern. Click or drag on the numbers to put the playhead there.
#include "ui/View.h"
#include "ui/stepgrid/StepModel.h"

#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui::stepgrid {

class StepRuler final : public View {
public:
    StepRuler(UiContext& context, StepModel& model);
    float left = 6.0f;                                  // where the first column begins, the same as in the cells below

    std::string hintText() override;
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;

private:
    void locate(float x);
    int columnAt(float x) const noexcept;
    StepModel& model_;
    int over_ = -1;
    Spring hover_{0.0f, 0.08f};
};

// One bar per page, like the parts of a story: the visible one is bright, and the playhead fills the one it is in.
class StepPages final : public View {
public:
    StepPages(UiContext& context, StepModel& model);
    std::function<void(int page)> onChoose;

    std::string hintText() override;
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;

private:
    RectF barOf(int page) const noexcept;
    int pageAt(float x) const noexcept;
    StepModel& model_;
    std::vector<Spring> lit_;
    int over_ = -1;
};

}  // namespace bitlody::ui::stepgrid
