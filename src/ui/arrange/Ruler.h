#pragma once
// The ruler above the timeline. From top to bottom: sections and markers, the loop, and the bar numbers, where the
// playhead is moved. The loop belongs to the session and is no step for undo; markers are.
#include "ui/DragGesture.h"
#include "ui/View.h"
#include "ui/arrange/Stage.h"
#include "ui/controls/TextField.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::arrange {

class SongDrag;

class Ruler final : public View {
public:
    Ruler(UiContext& context, Stage& stage);
    ~Ruler() override;

    std::function<void()> onPress;                      // the user works here: the panel gets the keyboard

    MarkerId selected() const noexcept { return marker_; }
    void forgetMarker() { marker_ = {}; }
    bool isBusy() const noexcept { return mode_ != Mode::none; }
    bool cancelDrag();                                  // false: there is none
    void songLoaded();                                  // another song: whatever goes on ends without a trace
    void rename(MarkerId marker);                       // types the name right in the ruler
    std::vector<MenuItem> menuAt(float x, float y);

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    std::string hintText() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void modifierKeysChanged(const juce::ModifierKeys& mods) override;

private:
    enum class Lane { markers, loop, numbers };
    enum class Part { nothing, body, start, end };
    struct Hit {
        Lane lane = Lane::numbers;
        Part part = Part::nothing;
        MarkerId marker;
    };
    enum class Mode { none, locate, zoom, undecided, newLoop, moveLoop, loopStart, loopEnd, newSection, moveMarker, markerStart, markerEnd };

    Hit hitAt(float x, float y) const;
    RectF areaOf(const Marker& marker, Tick next) const;        // where its name is drawn
    void drag(float x, float y, juce::ModifierKeys mods);
    void setLoop(LoopRange range);
    void locate(float x, juce::ModifierKeys mods);
    void updateCursor(const Hit& hit);
    void finishNaming(const std::string& name);

    Stage& stage_;
    DragGesture drag_;
    Mode mode_ = Mode::none;
    double grabbed_ = 0.0;                              // song position where the button went down
    float lastX_ = 0.0f, lastY_ = 0.0f, zoomY_ = 0.0f;
    EdgeScroll edge_;
    juce::ModifierKeys mods_;
    LoopRange before_;                                  // of the loop, for Esc
    bool onLoop_ = false;                               // the button went down on it
    std::unique_ptr<SongDrag> song_;                    // while markers are changed
    Marker old_;                                        // the marker as it was
    MarkerId marker_;                                   // selected
    MarkerId made_;                                     // by this drag
    std::optional<Hit> over_;
    float overX_ = 0.0f;
    Spring loopLight_{0.0f, 0.09f}, on_{0.0f, 0.10f};
    std::unique_ptr<TextField> name_;
    MarkerId naming_;
};

}  // namespace bitlody::ui::arrange
