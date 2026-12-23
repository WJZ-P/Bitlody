#pragma once
// The whole recording in a low strip above the waveform, with a frame around the part that is on screen: a scroll bar
// that shows where it scrolls. Drag the frame to move, its ends to zoom; click beside it to go there.
#include "ui/DragGesture.h"
#include "ui/View.h"
#include "ui/audioclip/AudioModel.h"

#include <string>

namespace bitlody::ui::audioclip {

class WaveOverview final : public View {
public:
    static constexpr int kHeight = 26;

    WaveOverview(UiContext& context, AudioModel& model) : View(context), model_(model) { id = "audio.overview"; }

    void draw(Canvas& c) override;
    void tick(double dt) override;
    std::string hintText() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    enum class Grip { none, frame, left, right, beside };
    Grip gripAt(float x) const;
    RectF frame() const;
    void setGrip(Grip grip);

    AudioModel& model_;
    WaveAxis axis_;                                             // of all of it
    Grip over_ = Grip::none, held_ = Grip::none;
    DragGesture drag_;
    double from_ = 0.0, to_ = 0.0;                              // on screen when the drag began
    Spring lift_{0.0f, 0.09f};
};

}  // namespace bitlody::ui::audioclip
