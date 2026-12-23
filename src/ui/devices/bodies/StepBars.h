#pragma once
// Columns whose heights are drawn with the mouse: waves, arpeggios, step patterns. The owner translates
// between them and the state of the device.
//
//     auto wave = std::make_unique<StepBars>(link, StepBars::Range{0, 15, 1, 0});
//     wave->read = [&link] { return levelsOf(link.state()); };
//     wave->write = [&link](const std::vector<float>& v) { link.changeState("Draw wave", ...); };
#include "ui/devices/Picture.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui {

class StepBars final : public Picture {
public:
    struct Range { float min = 0.0f, max = 1.0f, step = 0.0f, base = 0.0f; };      // step: of the values, 0 = any; base: where the bars grow from
    StepBars(DeviceLink& link, Range range);

    std::function<std::vector<float>()> read;               // asked when the device has changed
    std::function<void(const std::vector<float>&)> write;   // at once, with every step of the mouse
    std::function<std::string(int step, float value)> text; // for the bubble and the hint
    std::function<int()> current;                           // the step that sounds, -1: none
    std::optional<float> standard;                          // what a double click makes of a step
    int group = 4;                                          // every so many steps there is a stronger line

    // Where the sequence goes back to after the last step, as a bracket at the lower edge that can be dragged.
    std::function<int()> loopStart;
    std::function<void(int step)> moveLoop;

    void setRange(Range range);
    const std::vector<float>& values() const noexcept { return target_; }
    void change(std::vector<float> values);                 // as if drawn, one undo step

    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    std::string hintText() override;

protected:
    void drawPicture(Canvas& c, RectF plot) override;
    RectF plotArea() const override;

private:
    enum class Hold { none, draw, loop };
    int stepAt(float x) const noexcept;
    float valueAt(float y) const noexcept;
    float place(float value) const noexcept { return (value - range_.min) / (range_.max - range_.min); }
    void drawTo(float x, float y);
    void showValue(int step);
    void refresh();
    Range range_;
    std::vector<float> target_, shown_, light_;
    std::uint64_t seen_ = 0;
    int over_ = -1;
    bool overLoop_ = false;
    Hold hold_ = Hold::none;
    float lastX_ = 0.0f, lastY_ = 0.0f;
};

}  // namespace bitlody::ui
