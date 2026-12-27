#pragma once
// The part of the arrangement where time goes from left to right: lanes, grid, clips, automation curves and the
// playhead. It finds out what is below the pointer and starts the gesture that fits; what a gesture does is in
// ClipGestures.cpp and LaneGestures.cpp.
#include "ui/Overlay.h"
#include "ui/DragGesture.h"
#include "ui/View.h"
#include "ui/arrange/ClipPainter.h"
#include "ui/arrange/Gesture.h"
#include "ui/arrange/Lanes.h"
#include "ui/arrange/Stage.h"
#include "ui/arrange/Take.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bitlody::ui::arrange {

class Timeline final : public View, public DropTarget {
public:
    Timeline(UiContext& context, Stage& stage);
    ~Timeline() override;

    // ---- Told to the panel around it
    std::function<void()> onPress;                                  // the user works here: this panel gets the keyboard
    std::function<void(ClipId clip)> onOpen;                        // a clip was double-clicked
    std::function<void()> onAddTrack;                               // double click below the last track
    std::function<void(float x, float y)> onMenu;                   // right click; what is below it is selected and in `menuTarget`

    // What a menu is about.
    struct Target { TrackId track; ClipId clip; LaneId lane; int point = -1; Tick at = 0; };
    const Target& menuTarget() const noexcept { return target_; }
    void targetForKeyboard(Target target) { target_ = target; }     // a menu that opens without the mouse
    Target targetAt(float x, float y);

    bool isBusy() const noexcept { return gesture_ != nullptr; }
    bool isMovingByHand() const { return gesture_ != nullptr && gesture_->byHand(); }       // the hand shows what changes, so nothing else has to
    bool cancelGesture();                                           // false: there is none
    void songLoaded();                                              // another song: whatever goes on ends without a trace

    // Alt and the wheel change what is below the pointer: the gain of a clip, the value of a point.
    bool turnValue(float x, float y, float notches, bool fine);
    RectF areaOf(const Row& row, Tick from, Tick to) const;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    std::string hintText() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void modifierKeysChanged(const juce::ModifierKeys& mods) override;

    // ---- DropTarget
    bool canDrop(const DragItem& item, float x, float y) override;
    void dragLeft() override;
    void drop(const DragItem& item, float x, float y) override;

private:
    void showsTurning(const std::string& key);                      // the wheel has changed a value: more of it is the same step for undo
    struct Hit {
        enum class Part { nothing, body, start, end, loop, loopLine, fadeIn, fadeOut, gain, lane } part = Part::nothing;
        const Row* row = nullptr;                                   // valid until the next refresh of the stage
        const Track* track = nullptr;
        const Clip* clip = nullptr;
        const AutomationLane* lane = nullptr;
        LaneHit curve;
    };
    // The same without pointers, to compare two clicks.
    struct Spot {
        Hit::Part part = Hit::Part::nothing;
        LaneHit::Part curve = LaneHit::Part::nothing;
        TrackId track;
        ClipId clip;
        LaneId lane;
        int point = -1;
        friend bool operator==(const Spot& a, const Spot& b) noexcept { return a.part == b.part && a.curve == b.curve && a.track == b.track && a.clip == b.clip && a.lane == b.lane && a.point == b.point; }
    };
    struct Dropping {                                               // something that is dragged over the timeline
        bool fresh = false;                                         // makes a new track
        TrackId track;
        Tick at = 0, length = 0;
        std::string label;
        std::string file;
        bool isAudio = false;
        Color color;
    };

    Hit hitAt(float x, float y) const;
    Spot spotOf(const Hit& hit) const;
    Pointer pointerFor(float x, float y, juce::ModifierKeys mods) const;
    std::unique_ptr<Gesture> gestureFor(const Hit& hit, const Pointer& at, bool twice);
    bool doubleClick(const Hit& hit, const Pointer& at);
    void begin(std::unique_ptr<Gesture> gesture, const juce::MouseEvent& e, const Pointer& at);
    void end();
    void feed(const Pointer& at);                                   // passes a movement on to the gesture
    void look(float x, float y, juce::ModifierKeys mods);           // the pointer rests or moves without a button
    void updateCursor(const Hit& hit, juce::ModifierKeys mods);
    std::string describe(const Hit& hit, juce::ModifierKeys mods) const;

    void scrollAtEdges(double dt);
    void followPlayback(double dt);
    void settleEffects();                                           // gives dust and gliding clips their places

    void drawLanes(Canvas& c);
    void drawGrid(Canvas& c);
    void drawTrack(Canvas& c, const Row& row);
    void drawGroup(Canvas& c, const Row& row, const Track& group);
    void drawAutomation(Canvas& c, const Row& row);
    void drawProposal(Canvas& c);
    void updateProposal();
    void drawTake(Canvas& c);
    void drawDrop(Canvas& c);
    void drawPlayhead(Canvas& c);
    void drawPointers(Canvas& c);
    void drawInvitation(Canvas& c);
    ClipLook lookOf(const Track& track, const Clip& clip) const;
    float dimOf(TrackId track) const;

    Stage& stage_;
    ClipPainter painter_;
    LanePainter curves_;
    Take take_;

    std::unique_ptr<Gesture> gesture_;
    DragGesture drag_;
    Pointer last_;                                                  // of the gesture
    EdgeScroll edgeX_, edgeY_;
    Spot pressed_;                                                  // what the last press hit, for double clicks
    std::vector<ClipId> beforeClick_;                               // a first click on a selected MIDI clip selects it alone
    std::uint64_t beforeVersion_ = 0;
    Target target_;

    std::optional<Pointer> over_;                                   // the pointer without a button
    Hit::Part hoverPart_ = Hit::Part::nothing;
    ClipId hoverClip_;
    LaneId hoverLane_;
    LaneHit hoverCurve_;
    double turning_ = 0.0;                                          // seconds until the value beside the pointer goes
    Progress handles_{0.06f, false};                                // the handles of the clip below the pointer come out
    double seenFor_ = 0.0;                                          // seconds over the same clip: then a mark of an AI may go

    // What the pending proposal would do to the clips. Worked out once per proposal, not per frame.
    struct Ghost { Cow<Clip> clip; TrackId track; int color = 0; };
    std::vector<Ghost> ghosts_;
    std::unordered_set<ClipId> leaving_;                            // removed, or replaced by a ghost
    std::unordered_map<ClipId, NoteChanges> noteChanges_;
    const Project* ghostsOf_ = nullptr;
    std::uint64_t ghostsVersion_ = 0;
    Progress ghostsAppear_{0.18f};

    std::unordered_map<TrackId, Spring> dims_;                      // tracks that are not heard fade a little
    double lastTick_ = -1.0;                                        // of the playback
    Spring trail_{0.0f, 0.25f};
    std::optional<Dropping> dropping_;
};

}  // namespace bitlody::ui::arrange
