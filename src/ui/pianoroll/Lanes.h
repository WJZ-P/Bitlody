#pragma once
// The lanes below the notes: velocity, chance and controllers, one above the other, each as high as people pull it.
//
// Drawing passes over the values: freely, as a straight line (or with Alt) or as a curve; Ctrl/Cmd keeps one height.
// Alt-click puts a value back to normal. When several notes are selected only those change.
#include "ui/DragGesture.h"
#include "ui/Overlay.h"
#include "ui/View.h"
#include "ui/controls/Controls.h"
#include "ui/pianoroll/LaneKind.h"
#include "ui/pianoroll/Roll.h"
#include "ui/pianoroll/Stroke.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::roll {

enum class LaneShape { free, line, curve };

class Lane final : public View {
public:
    static constexpr int kLeast = 36, kUsual = 58, kMost = 260;

    // `margin`: width of the title on the left, where the notes have their keys.
    Lane(UiContext& context, Roll& roll, LaneKind kind, int margin);
    ~Lane() override;

    LaneKind kind;
    LaneShape shape = LaneShape::free;
    int height = kUsual;                                        // as wished; there may be less room
    std::function<std::vector<MenuItem>()> makeMenu;            // for a click on the title
    std::function<void()> onChanged;                            // the shape was changed

    bool isBusy() const noexcept { return stroke_ != nullptr || joint_.has_value(); }
    bool cancelDrag();
    void abandonDrag();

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
    void modifierKeysChanged(const juce::ModifierKeys& mods) override;

private:
    struct Spot { double tick = 0.0; double value = 0.0; };     // song position, value of the lane
    RectF body() const noexcept { return {static_cast<float>(margin_), 0.0f, area().w - static_cast<float>(margin_), area().h}; }
    Spot spotAt(float x, float y) const;
    float yOf(double value) const noexcept;
    double curve(double t) const noexcept;                      // 0..1 along a drawn line
    std::vector<NoteId> notesNear(double from, double to) const;
    void drawTitle(Canvas& c) const;
    void drawNotes(Canvas& c, RectF r) const;
    void drawControls(Canvas& c, RectF r) const;
    void drawPending(Canvas& c) const;                          // the line that is being pulled
    RectF shapeButton(int index) const noexcept;
    int shapeAt(float x, float y) const;
    void move(float x, float y, juce::ModifierKeys mods);
    void moveNotes(const Spot& now, juce::ModifierKeys mods);
    void moveControls(const Spot& now, juce::ModifierKeys mods);
    void applyNotes();
    void applyControls();
    void resetAt(double tick);
    void showValue(float x, int value);
    int controlAt(double songTick) const;                       // the value in effect
    int valueOf(const Note& n) const noexcept { return kind.id == LaneKind::chance ? n.chance : n.velocity; }

    Roll& roll_;
    const int margin_;
    std::unique_ptr<Stroke> stroke_;
    struct JointVelocity { std::uint64_t revision; NotesByClip notes; int value; };
    std::optional<JointVelocity> joint_;
    DragGesture drag_;
    juce::ModifierKeys buttons_, keys_;
    Spot press_, last_;
    bool erasing_ = false, dragged_ = false, line_ = false;
    std::map<NoteId, int> values_;                              // notes that have been passed
    std::map<Tick, int> points_;                                // controller values that have been drawn, by content position
    Tick from_ = 0, to_ = 0;                                    // ... and the part they cover
    int pass_ = 0;
    float x_ = 0.0f, y_ = 0.0f;
    bool over_ = false;
    double bubble_ = 0.0;                                       // seconds the value stays on show
    double wheelLeft_ = 0.0;
};

class LaneStack final : public View {
public:
    static constexpr int kGap = 6;                              // above every lane: pull there

    LaneStack(UiContext& context, Roll& roll, int margin);
    ~LaneStack() override;

    std::function<void()> onResize;                             // the panel has to be laid out again
    int wantedHeight() const;                                   // with the gaps
    void layOut(int height);

    bool isOpen() const noexcept { return open_; }
    void setOpen(bool open);
    void show(LaneKind kind);                                   // adds a lane, or brings back a closed one
    std::vector<MenuItem> menu(Lane* lane);                     // what can be shown; for a lane: instead of it
    const std::vector<std::unique_ptr<Lane>>& lanes() const noexcept { return lanes_; }

    bool cancelDrag();
    void abandonDrag();
    void resized() override;

private:
    Lane& add(LaneKind kind);
    void remove(Lane* lane);
    void choose(Lane* lane, LaneKind kind);
    void save();
    void askController(Lane* lane);

    static constexpr int kMostLanes = 4;
    Roll& roll_;
    const int margin_;
    bool open_ = true;
    std::vector<std::unique_ptr<Lane>> lanes_;
    std::vector<std::unique_ptr<Splitter>> handles_;
    int before_ = 0;                                            // height of a lane when its handle was taken,
    int top_ = 0;                                               // and where this view began then
    int granted_ = 0;
};

}  // namespace bitlody::ui::roll
