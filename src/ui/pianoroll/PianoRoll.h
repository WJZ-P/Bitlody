#pragma once
// The piano roll: shows and edits the clip in EditorState::clip. createPianoRoll() in ui/Panels.h makes one.
//
// The parts are views of their own (RollToolbar, RollRuler, RollKeys, NoteArea, LaneStack); what they share is in
// Roll. This class lays them out, gives them the news about the song, follows the playhead and knows what the
// keyboard shortcuts of the panel do.
#include "ui/Panels.h"
#include "ui/View.h"
#include "ui/controls/Scroll.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/pianoroll/Compare.h"
#include "ui/pianoroll/NotePainter.h"
#include "ui/pianoroll/Roll.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui { class EmptyState; }

namespace bitlody::ui::roll {

class LaneStack;
class NoteArea;
class RollKeys;
class RollMenus;
class RollRuler;
class RollToolbar;

class PianoRoll final : public View, public ShortcutTarget, public DockTools, public Locator {
public:
    static constexpr int kKeys = 58, kMargin = 6;

    explicit PianoRoll(UiContext& context);
    ~PianoRoll() override;

    Roll& roll() noexcept { return roll_; }                     // for tests
    NoteArea& notes() noexcept { return *notes_; }
    LaneStack& lanes() noexcept { return *lanes_; }

    std::function<void()> actionFor(const std::string& id) override;
    View* dockTools() override;
    std::optional<RectF> locate(TrackId track, ClipId clip, DeviceId device, bool scrollThere) override;

    bool keyPressed(const juce::KeyPress& key) override;
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override { layOut(); }
    void childrenChanged() override { layOut(); }               // the dock takes the tool bar
    void visibilityChanged() override;

private:
    void songChanged(const DocumentChange& change, const ProjectDiff* diff);
    void editorChanged();
    void proposalChanged();
    void showWhatIsThere();                                     // the clip, or why there is none
    bool cancelGestures();
    void abandonGestures();
    void layOut();
    void follow();
    void listen(double from, double to);
    void syncBars();
    void createClip();
    void openMenu();                                            // at the selected notes, for the keyboard
    void zoomToSelection();
    void setGrid(Tick ticks);
    void compare();

    Roll roll_;
    NotePainter painter_;
    Compare compare_;
    std::unique_ptr<RollRuler> ruler_;
    std::unique_ptr<RollKeys> keys_;
    std::unique_ptr<NoteArea> notes_;
    std::unique_ptr<LaneStack> lanes_;
    std::unique_ptr<RollMenus> menus_;
    std::unique_ptr<RollToolbar> toolbar_;
    std::unique_ptr<EmptyState> nothing_, audio_;
    Scroller across_, down_;
    std::unique_ptr<ScrollBar> acrossBar_, downBar_;

    NoteChanges proposed_;                                      // what the bar asks about; stays while before and after are compared
    struct Look { double start, scale, top, row; };
    std::optional<Look> beforeZoom_, zoomed_;                   // Z goes there and back
    double heard_ = 0.0;                                        // up to where hits have been shown
    bool wasPlaying_ = false, laying_ = false, following_ = false;
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui::roll
