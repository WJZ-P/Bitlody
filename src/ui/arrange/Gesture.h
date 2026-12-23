#pragma once
// What the mouse does in the timeline between pressing and releasing a button. The timeline decides which gesture
// begins, sends it every movement of the pointer (also when a key is pressed or the view scrolls below it) and
// draws what it wants to show. A gesture works everything out from its beginning again each time.
#include "ui/arrange/Stage.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::arrange {

// The pointer in the timeline, and the song position below it.
struct Pointer {
    float x = 0.0f, y = 0.0f;
    double tick = 0.0;
    juce::ModifierKeys mods;
};

class Gesture {
public:
    virtual ~Gesture() = default;

    virtual void press(const Pointer& /*at*/) {}        // right away, when it acts without waiting for a movement
    virtual void move(const Pointer& at) = 0;           // this is a drag
    virtual void finish(const Pointer& /*at*/) {}       // the end of a drag
    virtual void click(const Pointer& /*at*/) {}        // released without having moved
    virtual void cancel() {}                            // Esc or the other button: everything as before
    virtual void abandon() {}                           // another song was opened

    virtual void tick(double /*dt*/) {}
    virtual void draw(Canvas& /*c*/) {}                 // on top of everything
    virtual float lift(ClipId /*clip*/) const { return 0.0f; }          // 0..1, clips in the hand
    virtual bool showsHidden(ClipId /*clip*/) const { return false; }   // what its edges hide should be seen as well
    virtual juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys mods) const = 0;
    virtual std::string readout() const { return {}; }  // for the status line
    // Where the view goes when the pointer comes to its edge. Up and down only where another row means something: who
    // pulls the end of a clip in the last visible row does not want to see other tracks.
    enum class Follow { nowhere, sideways, everywhere };
    virtual Follow follows() const { return Follow::sideways; }
    virtual bool byHand() const { return true; }        // false: what it does to the song is shown with the usual effects
};

// Snaps to things as well as to the grid: edges of clips, markers, the loop and the playhead win when they are
// close to the pointer.
class Magnets {
public:
    // without: clips that are being moved themselves
    Magnets(const Stage& stage, const std::vector<ClipId>& without);
    Tick snap(double tick, juce::ModifierKeys mods) const;
    // The start of something with a length: its end may be what is attracted.
    Tick snapWhole(double start, Tick length, juce::ModifierKeys mods) const;

private:
    static constexpr double kReach = 6.0;               // units
    std::optional<double> nearest(double tick) const;   // distance to the closest thing in reach
    const Stage& stage_;
    std::vector<Tick> places_;
};

// Pressing a clip selects it at once; Shift and Ctrl add it. A selected clip stays selected together with the others, so
// that they can be dragged. Returns whether it was selected before.
bool takeHold(Stage& stage, ClipId clip, juce::ModifierKeys mods);

// Cuts clips at a position; the ones that do not reach over it stay as they are. Both halves of a selected clip are
// selected afterwards. Returns false when nothing was cut.
bool cutClips(Stage& stage, std::vector<ClipId> clips, Tick at);

// ---- On clips
std::unique_ptr<Gesture> moveClipsGesture(Stage& stage, const Pointer& at, ClipId grabbed);
enum class Pull { edge, loop, stretch };                // what happens to the content
std::unique_ptr<Gesture> resizeClipsGesture(Stage& stage, const Pointer& at, ClipId grabbed, edit::Edge edge, Pull pull);
std::unique_ptr<Gesture> loopLengthGesture(Stage& stage, const Pointer& at, ClipId grabbed);
std::unique_ptr<Gesture> slipClipsGesture(Stage& stage, const Pointer& at, ClipId grabbed);
std::unique_ptr<Gesture> fadeClipsGesture(Stage& stage, const Pointer& at, ClipId grabbed, edit::Edge edge);
std::unique_ptr<Gesture> gainClipsGesture(Stage& stage, View& owner, const Pointer& at, ClipId grabbed);
std::unique_ptr<Gesture> cutGesture(Stage& stage, const Pointer& at);
enum class Sweep { erase, mute };
std::unique_ptr<Gesture> sweepGesture(Stage& stage, const Pointer& at, Sweep what);

// ---- On empty places
std::unique_ptr<Gesture> drawClipGesture(Stage& stage, const Pointer& at, TrackId track);
std::unique_ptr<Gesture> selectAreaGesture(Stage& stage, const Pointer& at);
std::unique_ptr<Gesture> panGesture(Stage& stage, const Pointer& at);

// ---- On automation
std::unique_ptr<Gesture> movePointsGesture(Stage& stage, View& owner, const Pointer& at, LaneId lane, int point);
enum class NewPoint { onCurve, atPointer };
std::unique_ptr<Gesture> addPointGesture(Stage& stage, View& owner, const Pointer& at, LaneId lane, NewPoint where);
std::unique_ptr<Gesture> bendGesture(Stage& stage, const Pointer& at, LaneId lane, int from);
std::unique_ptr<Gesture> drawAutomationGesture(Stage& stage, View& owner, const Pointer& at, LaneId lane);
std::unique_ptr<Gesture> erasePointsGesture(Stage& stage, const Pointer& at, LaneId lane);
std::unique_ptr<Gesture> selectPointsGesture(Stage& stage, const Pointer& at, LaneId lane);

}  // namespace bitlody::ui::arrange
