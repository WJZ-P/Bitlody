#pragma once
// The strip above the notes: bar numbers, the loop of the song, how far the clip goes, and the chords of the song in
// these bars: what all tracks play together, which is what a melody has to fit to.
#include "core/Diff.h"
#include "ui/DragGesture.h"
#include "ui/View.h"
#include "ui/pianoroll/Roll.h"

#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui::roll {

class RollRuler final : public View {
public:
    static constexpr int kHeight = 18, kChordHeight = 16;

    RollRuler(UiContext& context, Roll& roll);

    std::function<void(float x, float y, Tick at)> onMenu;      // the right mouse button; at: the position in the song
    bool cancelDrag();                                          // puts the clip or the loop back; false when nothing was dragged
    void abandonDrag();                                         // the clip is gone

    void songChanged(const ProjectDiff* diff);                  // null: anything may be different
    bool showsChords() const noexcept { return chordsOn_ && (!roll_.isDrums() || roll_.multiClip()); }
    bool wantsChords() const noexcept { return chordsOn_; }
    void setChords(bool on);

    void draw(Canvas& c) override;
    void tick(double dt) override;
    std::string hintText() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseMagnify(const juce::MouseEvent& e, float factor) override;

private:
    // Parts of the strip, and what a drag there does.
    enum class Part { none, numbers, loopEmpty, loopStart, loopEnd, loopMiddle, clipEnd, passEnd, chord };
    enum class Drag { none, open, locate, zoom, loop, clip };
    struct Name { Tick start, end; std::string text; };

    Part partAt(float x, float y) const;
    void updateCursor(Part part);
    void drag(float x, juce::ModifierKeys mods);
    void setLoop(Tick from, Tick to, bool on);
    void changeClip(const std::string& label, const std::function<void(Project&)>& change);
    void endDrag();
    bool scrollAtEdges(double dt);
    void readChords();
    const Name* chordAt(float x) const;
    Tick snapped(double tick, juce::ModifierKeys mods) const;

    Roll& roll_;
    DragGesture drag_;
    Part part_ = Part::none, over_ = Part::none;
    Drag mode_ = Drag::none;
    double pressTick_ = 0.0, pressScale_ = 1.0;
    LoopRange pressLoop_;
    ProjectPtr pressSong_;                                      // while the clip is dragged: how it was
    bool grouped_ = false, applying_ = false, foreign_ = false; // the drag is one undo step; somebody else changed the song meanwhile
    float overX_ = 0.0f;
    bool chordsOn_ = true, stale_ = true;
    double quiet_ = 0.0;                                        // seconds since the notes were changed last
    std::vector<Name> chords_;
};

}  // namespace bitlody::ui::roll
