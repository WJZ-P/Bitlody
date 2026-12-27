#pragma once
// The recording of the clip: a ruler with the bars of the song, the clip as a window onto the recording, the waveform
// with its fades and gain, the places where it can be sliced, and a scale with the time in the file.
//
//     drag an end or the title of the window          other start and end; another part of the recording
//     the little squares, the bar at the lower edge   fades, gain
//     click, drag on the wave                         playhead, selection
#include "core/Diff.h"
#include "ui/Anim.h"
#include "ui/DragGesture.h"
#include "ui/View.h"
#include "ui/audioclip/AudioModel.h"
#include "ui/audioclip/SongGrid.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::audioclip {

class WaveView final : public View {
public:
    static constexpr float kRuler = 20.0f, kStrip = 17.0f, kScale = 15.0f;

    WaveView(UiContext& context, AudioModel& model);

    // What can be taken hold of.
    enum class Grip { none, ruler, start, end, slip, fadeIn, fadeOut, gain, rangeStart, rangeEnd, cut, wave };
    Grip gripAt(float x, float y) const;

    std::function<void(float x, float y)> onMenu;

    // ---- For the panel
    bool cancelDrag();                                          // false: nothing was being dragged
    void letGo() { if (drag_.active()) finish(); }              // what was done so far stays
    bool isDragging() const noexcept { return drag_.active(); }
    void clipChanged();                                         // another one is shown
    void songChanged(const DocumentChange& change);             // values glide to where they are now
    void zoomBy(double factor);                                 // around the playhead when it is on screen
    RectF windowArea() const;                                   // the clip
    RectF selectionArea() const;
    float xOf(Tick tick) const { return model_.axis.xOf(model_.time().placeAt(static_cast<double>(tick))); }
    Tick nearestGrid(Tick tick) const noexcept { return grid_.nearest(model_.tempo(), tick); }

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    std::string hintText() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseMagnify(const juce::MouseEvent& e, float factor) override;
    void modifierKeysChanged(const juce::ModifierKeys& mods) override;

private:
    // The clip as it is drawn: on its way to what the song says.
    struct Shown { double begin = 0.0, end = 0.0, fadeIn = 0.0, fadeOut = 0.0; float gainDb = 0.0f; };
    Shown target() const;
    Shown shown() const;
    // Where its parts are.
    struct Shape {
        float left = 0.0f, right = 0.0f;                        // of the window
        float fadeInX = 0.0f, fadeOutX = 0.0f, gainX = 0.0f;    // centres of the handles
        float bar = 5.0f;                                       // width of the ends
        bool tiny = false;                                      // too small for handles
    };
    Shape shapeOf(const Shown& s) const;
    RectF strip() const noexcept { return {0.0f, kRuler + 2.0f, area().w, kStrip}; }
    RectF waves() const noexcept { return {0.0f, kRuler + 2.0f + kStrip, area().w, std::max(1.0f, area().h - kRuler - 2.0f - kStrip - kScale)}; }
    std::vector<RectF> lanes() const;

    // ---- Dragging
    void begin(const juce::MouseEvent& e, Grip grip);
    void follow();
    void dragEdge(edit::Edge edge);
    void dragSlip();
    void dragFade(bool in);
    void dragGain();
    void dragRange();
    void dragCut();
    void finish();
    void end();
    void locate(float x);
    void scrollAtEdge(double dt);
    void hover(Grip grip);
    void updateCursor();
    Tick snapped(double place, bool toClip) const;              // to the grid, to beginnings of sounds...
    void showValue(RectF at, const std::string& text);
    std::string valueText() const;                              // of what is being dragged
    double secondsBetween(Tick from, Tick to) const;            // of the song

    // ---- Drawing
    void drawRuler(Canvas& c, const Shape& shape);
    void drawLines(Canvas& c);
    void drawWave(Canvas& c, const Shown& s);
    void drawFades(Canvas& c, const Shown& s, const Shape& shape);
    void drawSelection(Canvas& c);
    void drawCuts(Canvas& c);
    void drawAnchors(Canvas& c);
    void drawWindow(Canvas& c, const Shape& shape);
    void drawHandles(Canvas& c, const Shown& s, const Shape& shape);
    void drawProposal(Canvas& c);
    void drawPlayhead(Canvas& c);
    void drawScale(Canvas& c);
    void drawMissing(Canvas& c);

    AudioModel& model_;
    SongGrid grid_;
    Grip over_ = Grip::none, held_ = Grip::none;
    int cut_ = -1;                                              // under the pointer or held
    float mouseX_ = -1.0f, mouseY_ = 0.0f;

    // The drag, and everything as it was when it began
    DragGesture drag_;
    bool applying_ = false, byContent_ = false, panning_ = false, moved_ = false;
    std::optional<Track> trackBefore_;
    std::optional<ClipTime> timeBefore_;
    Clip clipBefore_;
    double pressed_ = 0.0, grab_ = 0.0, viewBefore_ = 0.0;      // pressed_: the place; grab_: from there to what it holds, seconds
    Range rangeBefore_;
    std::optional<Tick> line_;                                  // that something has just snapped to

    // Motion
    Shown last_;                                                // as of the last frame
    Spring begin_{0.0f, 0.16f, 0.9f}, end_{0.0f, 0.16f, 0.9f}, fadeIn_{0.0f, 0.16f, 0.9f}, fadeOut_{0.0f, 0.16f, 0.9f}, gain_{0.0f, 0.16f, 0.9f};     // distances still to go
    Spring handles_{0.0f, 0.06f}, lift_{0.0f, 0.09f};
    Progress appear_{0.18f}, turn_{0.24f}, ripple_{0.22f};
    float rippleX_ = 0.0f, rippleY_ = 0.0f;
    Flash undone_{0.24f}, snap_{0.09f};
    std::vector<float> cutGlow_;
    double heard_ = 0.0;                                        // up to where the cuts have lit up
};

// "0:03.120", as fine as asked for.
std::string timeText(double seconds, int decimals);
std::string gainText(double db);                                // "+3.0 dB", "-∞ dB"

}  // namespace bitlody::ui::audioclip
