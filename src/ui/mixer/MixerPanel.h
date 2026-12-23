#pragma once
// The mixer: a strip for every track, group and return, side by side, and the master with its analysis at the right
// edge, which stays while the strips scroll.
//
// The panel follows the song: with every frame it compares what it shows with the present state and lets strips
// glide, fold, assemble or crumble. Strips are made when they come into view for the first time, so that a song with
// hundreds of tracks costs no more than one with ten.
//
// Keys: arrows left and right change the track, up and down its level; the rest comes from overlay/Shortcuts.h.
#include "ui/DragGesture.h"
#include "ui/Panels.h"
#include "ui/controls/Indicators.h"
#include "ui/controls/Scroll.h"
#include "ui/mixer/Glide.h"
#include "ui/mixer/MasterInfo.h"
#include "ui/mixer/MixerTools.h"
#include "ui/mixer/Strip.h"
#include "ui/overlay/Shortcuts.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::mixer {

class MixerPanel final : public View, public StripHost, public DropTarget, public ShortcutTarget, public Locator, public DockTools, private juce::Timer {
public:
    explicit MixerPanel(UiContext& context);
    ~MixerPanel() override;

    // Levels from somewhere else than the engine, for tests and pictures.
    std::function<MeterReading(TrackId track)> levels;
    void setScope(const ScopeBuffer* scope) { info_.setScope(scope); }

    // ---- How it looks; remembered in the settings
    enum class Width { automatic, narrow, normal, wide };
    Width width() const noexcept { return width_; }
    void setWidth(Width width);
    const Parts& parts() const noexcept { return parts_; }
    void setParts(Parts parts);
    bool showsAnalysis() const noexcept { return analysis_; }
    void setAnalysis(bool shown);
    std::vector<MenuItem> viewMenu();

    // ---- For the tools in the tab bar, menus and tests
    bool anyMuted() const noexcept { return muted_ > 0; }
    bool anySoloed() const noexcept { return soloed_ > 0; }
    void select(TrackId track, juce::ModifierKeys mods = {});
    Strip* strip(TrackId track) const;                       // null when it has not been in view yet
    Strip& master() noexcept { return *master_; }
    double scrollPosition() const noexcept { return scroller_.position(); }
    void scrollTo(double position, bool smooth);
    bool cancelDrag();                                       // Esc
    void copySettings(TrackId from);                         // level, pan, sends and effects
    void pasteSettings(const std::vector<TrackId>& to);
    bool canPaste() const noexcept { return copied_ != nullptr; }
    void resetMix(const std::vector<TrackId>& tracks);       // 0 dB in the centre, all sends off

    // ---- StripHost
    std::vector<TrackId> meant(TrackId track) const override;
    void pressed(TrackId track) override;
    void clicked(TrackId track, juce::ModifierKeys mods) override;
    MeterReading level(TrackId track) override;
    void resetAllPeaks() override;
    void openDevice(TrackId track, DeviceId device) override;
    void showMenu(TrackId track, View& owner, float x, float y) override;
    void showOutputs(TrackId track, View& owner) override;
    void toggle(Switch what, TrackId track, bool on, juce::ModifierKeys mods) override;
    void headerDragged(Strip& strip, const juce::MouseEvent& e) override;
    void headerReleased(Strip& strip, bool commit) override;
    void draggedOver(Strip& strip, std::optional<gfx::Point> at) override;

    // ---- DropTarget: sounds and files become new tracks
    bool canDrop(const DragItem& item, float x, float y) override;
    void dragLeft() override;
    void drop(const DragItem& item, float x, float y) override;

    // ---- ShortcutTarget, Locator, DockTools
    std::function<void()> actionFor(const std::string& id) override;
    std::optional<RectF> locate(TrackId track, ClipId clip, DeviceId device, bool scrollThere) override;
    View* dockTools() override { return &tools_; }

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;
    std::string hintText() override;

private:
    static constexpr float kGap = 4.0f;                      // between strips
    class Lane;
    class AddStrip;
    class GhostStrip;

    // A track in the row, whether its strip exists yet or not.
    struct Channel {
        TrackId id;
        std::shared_ptr<const Track> track;
        std::shared_ptr<const Track> proposed;               // as an AI wants it; null: as it is
        int depth = 0;                                       // groups around it
        int members = 0;                                     // tracks inside of it, on all levels
        bool hidden = false;                                 // in a folded group
        bool ghost = false;                                  // exists only in the proposal
        bool removed = false;                                // the proposal deletes it
        bool dragged = false;
        double born = -10.0;                                 // when it was made: a fresh strip assembles
        bool audible = true, soloed = false, silenced = false;               // the last two with the groups around it
        const void *shown = nullptr, *shownProposed = nullptr;               // the states its strip has been given
        PeakMemory peaks;
        std::unique_ptr<Strip> strip;                        // refers to `peaks`
        std::unique_ptr<GhostStrip> shadow;                  // instead of a strip, for a ghost
        Glide x, width;
        View* view() const noexcept;
    };
    // A deleted track while its strip falls apart. The whole channel, because the strip refers to its peaks.
    struct Leaving {
        std::unique_ptr<Channel> channel;
        Progress progress{0.18f, false};
    };
    // Strips on their way to another place.
    struct Reorder {
        std::vector<TrackId> tracks;                         // without the members of dragged groups
        float grab = 0.0f;                                   // from the left edge of the block to the pointer
        float pointer = 0.0f, start = 0.0f;                  // in the lane; start: where it was pressed
        TrackId before, parent;                              // where they would go; no `before`: to the end
        bool returns = false;
    };
    struct Stop { TrackId before, parent; float place = 0.0f; };             // where dragged strips can go

    // ---- Following the song
    void sync();
    void readChannels(const Project& song, const Project* proposed, bool animated);
    void updateStrips(const Project& song, bool all, bool animated);
    void updateAudible(const Project& song);
    void updateLayout();
    void layOut(bool animated);
    void placeStrips();
    Channel* find(TrackId id) const;
    Strip& makeStrip(Channel& channel);
    void remove(std::unique_ptr<Channel> channel, bool animated);
    TrackId selectedTrack() const;                           // the last clicked one, or the first
    std::vector<TrackId> selectedTracks(bool withMaster = false) const;

    // ---- Doing things
    void moveSelection(int direction, bool extend);
    void nudgeVolume(double by);
    void reveal(TrackId track, bool smooth);
    void finishReorder(bool commit);
    void updateReorder();
    void autoScroll(double dt);
    void removeTracks(const std::vector<TrackId>& tracks);
    std::vector<MenuItem> outputItems(const Track& track);   // where it and the others that are meant can go
    void notePeaks();
    void timerCallback() override { requestFrame(); }        // small rings turn while plug-ins load
    void drawTrays(Canvas& c) const;
    void saveView() const;

    std::vector<std::unique_ptr<Channel>> channels_;         // in the order of the song
    std::vector<Leaving> leaving_;
    std::vector<Channel*> open_;                             // groups around the strip that is being placed
    std::vector<Stop> stops_;
    ProjectPtr song_;                                        // what is shown
    std::string shared_;                                     // of groups and returns: what other strips tell about them
    bool stale_ = true, loaded_ = true, everything_ = true;  // to do: read the song; it is another one; refresh every strip
    bool chinese_ = true;

    Width width_ = Width::automatic;
    Parts parts_;
    bool analysis_ = true;
    StripLayout layout_;
    int groupLevels_ = 0;                                    // room for brackets above the strips
    float blockWidth_ = 0.0f;                                // of the strips in the hand
    float addWidth_ = 0.0f;                                  // of the place for a new track, which takes what is left
    int muted_ = 0, soloed_ = 0;                             // tracks
    bool playing_ = false;

    Scroller scroller_;
    std::optional<Reorder> reorder_;
    std::optional<gfx::Point> over_;                         // in the lane: where something is that is being dragged over it
    const Strip* overStrip_ = nullptr;                       // the strip that told; only for comparing
    bool dropping_ = false;
    TrackId shownTrack_;                                     // selected when it was last revealed
    TrackId rangeEnd_;                                       // moving end of a selection made with Shift and the arrows
    double nudgeEnds_ = 0.0;                                 // of a change of level with the arrow keys
    std::shared_ptr<const Track> copied_;
    float scale_ = 1.0f;

    std::unique_ptr<View> lane_;                             // the strips are in there
    std::unique_ptr<View> add_;
    Glide addX_;
    std::unique_ptr<Strip> master_;
    PeakMemory masterPeaks_;
    MasterInfo info_;
    ScrollBar bar_{ui, scroller_, false};
    EmptyState empty_;
    IconButton options_;
    MixerTools tools_;
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui::mixer
