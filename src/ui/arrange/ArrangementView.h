#pragma once
// The arrangement: toolbar, ruler, track headers and the timeline, and everything that concerns more than one of them:
// scrolling and zooming, the keyboard, context menus, and what happens when the song changes.
#include "core/Diff.h"
#include "core/Document.h"
#include "ui/Overlay.h"
#include "ui/Panels.h"
#include "ui/View.h"
#include "ui/arrange/EmptySong.h"
#include "ui/arrange/Headers.h"
#include "ui/arrange/Ruler.h"
#include "ui/arrange/Stage.h"
#include "ui/arrange/Timeline.h"
#include "ui/arrange/Toolbar.h"
#include "ui/controls/Button.h"
#include "ui/controls/Scroll.h"
#include "ui/overlay/Shortcuts.h"

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::arrange {

class ArrangementView final : public View, public ShortcutTarget, public Locator {
public:
    explicit ArrangementView(UiContext& context);
    ~ArrangementView() override;

    void draw(Canvas& c) override;
    void drawOver(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseMagnify(const juce::MouseEvent& e, float factor) override;

    std::function<void()> actionFor(const std::string& id) override;
    std::optional<RectF> locate(TrackId track, ClipId clip, DeviceId device, bool scrollThere) override;

private:
    enum class Area { timeline, headers, ruler };           // where the user has clicked last: F2 and Delete mean what is there
    struct Sight { double from = 0.0, to = 0.0, y = 0.0; };         // what is on show

    void touched(Area area);
    void songChanged(const DocumentChange& change, const ProjectDiff* diff);
    void noteMovedParam(const DocumentChange& change, const ProjectDiff& diff);
    void showEmptySong(bool empty);

    // ---- The view
    void fit();                                             // a song that has just been opened
    void showAll();
    void zoom(double factor, float x);                      // x: in the timeline, stays where it is
    void zoomInPlace(double factor);                        // around the playhead, or the middle
    void zoomRows(float factor, float y);
    void zoomToSelection();                                 // and back again
    bool canZoomToSelection() const { return sight_.has_value() || selectedTime().has_value(); }
    std::optional<std::pair<Tick, Tick>> selectedTime() const;
    void revealClip(ClipId clip);
    void revealTrack(TrackId track);

    // ---- Actions.cpp: what the keys and menus do
    std::function<void()> editActionFor(const std::string& what);           // "copy", for clips or automation points
    std::function<void()> viewActionFor(const std::string& id);
    std::function<void()> trackActionFor(const std::string& id);
    std::function<void()> selectedTracksActionFor(const std::string& id, const Track& current);
    bool hasPoints() const noexcept { return stage_.pointsOf && !stage_.points.empty(); }
    void copyPoints(bool cut);
    void pastePoints();
    void removePoints();
    void nudgePoints(double normal);
    void nudgeClips(int direction, bool fine);
    void splitAtPlayhead();
    void muteClips();
    void openClip(ClipId clip, bool closes);                // closes: when it is open already
    void stepTrack(int direction);
    void stepClip(int direction, bool extend);
    void toggleAutomation();
    void toggleFold();
    void changeHeights(float factor);
    void renameSelected();
    void openContextMenu();                                 // for the keyboard: at what is selected
    std::vector<ClipId> clipsAtPlayhead() const;            // on the selected tracks

    // ---- Menus.cpp
    void showTimelineMenu(float x, float y);
    void showHeaderMenu(TrackId track, LaneId lane, View& owner, float x, float y);
    std::vector<MenuItem> headerMenu(TrackId track);
    std::vector<MenuItem> laneMenu(TrackId track, LaneId lane, int point, Tick at);
    void addPointItems(std::vector<MenuItem>& items, TrackId track, LaneId lane, int point);
    MenuItem inputMenu(const Track& track, const Json& target);
    MenuItem monitorMenu(const Track& track, const Json& target);
    void chooseParam(TrackId track, LaneId lane, View& owner, RectF anchor);

    Stage stage_;
    Toolbar toolbar_;
    Button addTrack_;
    HeaderList headers_;
    Ruler ruler_;
    Timeline timeline_;
    ScrollBar bar_;
    EmptySong empty_;

    Area area_ = Area::timeline;
    bool fresh_ = true;                                     // nobody has seen this song here yet
    std::optional<Sight> sight_;                            // where Z goes back to
    Sight zoomed_;                                          // where it has gone
    std::optional<std::pair<TrackId, ParamRef>> lastMoved_; // the parameter that somebody moved last
    DockTab lastEditor_ = DockTab::pianoRoll;               // which of the two shows the notes of a clip

    // Clips that are moved with the arrow keys: every press starts from the song before the first one.
    struct Nudge { std::vector<ClipId> clips; ProjectPtr start, result; Tick ticks = 0; };
    Nudge nudge_;

    struct CopiedPoint { Tick at; double normal, curve; bool hold; };       // heights instead of values, so that they fit everywhere
    std::vector<CopiedPoint> points_;
    std::optional<double> copiedValue_;                     // of one point, normalised
    bool pastesPoints_ = false;                             // points were copied last, not clips

    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui::arrange
