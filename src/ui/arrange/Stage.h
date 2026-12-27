#pragma once
// What the views of the arrangement share: the axes, what is known about the song, and what is going on at the
// moment. One per panel, owned by ArrangementView; the views keep a reference.
#include "ui/Overlay.h"
#include "ui/arrange/Effects.h"
#include "ui/arrange/Grid.h"
#include "ui/arrange/Lanes.h"
#include "ui/arrange/Rows.h"
#include "ui/arrange/SongIndex.h"
#include "ui/arrange/TimeAxis.h"
#include "ui/controls/Scroll.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::arrange {

namespace size {
inline constexpr float headers = 204.0f, toolbar = 38.0f, ruler = 34.0f;
inline constexpr float below = 76.0f;               // empty space behind the last row: new tracks go there
}  // namespace size

// A view follows a drag that comes near its edge: 60 units per second where the zone at the edge begins, 900 far outside.
// One per direction. A drag that begins inside of the zone has to go a little further out first, or to leave the zone
// once: who takes something that lies at the edge does not want the view to run away.
class EdgeScroll {
public:
    void begin(float at) noexcept {
        start_ = at;
        waits_ = true;
    }
    // Units per second, below 0 towards the beginning. `at` is the pointer in a view of this length.
    float speed(float at, float length) noexcept {
        const float before = kZone - at, after = at - (length - kZone);
        if (before <= 0.0f && after <= 0.0f) {
            waits_ = false;
            return 0.0f;
        }
        if (waits_ && (before > 0.0f ? start_ - at : at - start_) < 4.0f) return 0.0f;
        waits_ = false;
        const float depth = std::max(before, after), fast = 60.0f + 840.0f * std::min(1.0f, depth / (kZone + 60.0f));
        return before > 0.0f ? -fast : fast;
    }

private:
    static constexpr float kZone = 20.0f;
    float start_ = 0.0f;
    bool waits_ = false;
};

struct Stage {
    explicit Stage(UiContext& context) : ui(context), index(context), effects(context), lanes(context) {}

    UiContext& ui;
    SongIndex index;
    TimeAxis axis;                                  // sideways
    Scroller scroll;                                // up and down
    Rows rows;
    Grid grid;
    Effects effects;
    LaneInfos lanes;
    float density = 1.0f;                           // physical pixels per unit, of the last picture

    // ---- Selected points of one automation lane, by index
    LaneId pointsOf;
    std::vector<int> points;

    // ---- What goes on
    bool followPaused = false;                      // while it plays the user has looked somewhere else, so the view stays there
    bool dragging = false;                          // the mouse holds something of the timeline or a header
    std::optional<Tick> dropAt;                     // where something that is dragged in would land, for the ruler
    std::optional<Tick> pointerAt;                  // the pointer is over this position of the timeline, for the ruler
    // Where tracks would go that are moved or dropped between others: a line across headers and timeline.
    struct Insertion { float y = 0.0f; int depth = 0; Color color; };       // y: in the content, not on the screen
    std::optional<Insertion> insertion;

    // Brings everything up to date with the song and the editor. Call it before looking at any of it.
    void refresh();

    // ---- Places
    float scrollY() const noexcept { return static_cast<float>(std::round(scroll.position() * static_cast<double>(density))) / density; }
    float yOf(const Row& row) const noexcept { return row.y() - scrollY(); }
    const Row* rowAt(float y) const noexcept { return rows.at(y + scrollY()); }
    bool isBelowTracks(float y) const noexcept;     // behind the last track that is not a return: that is where new ones go

    // ---- Snapping. Shift turns it around: off while it is on, on while it is off.
    bool snaps(juce::ModifierKeys mods) const noexcept { return ui.session.editor().snap != mods.isShiftDown(); }
    Tick snapped(double tick, juce::ModifierKeys mods, Grid::Round round = Grid::Round::nearest) const noexcept;

    // ---- Selection. These tell the other panels.
    void selectOnly(ClipId clip);                   // and its track; an open editor shows it
    void toggle(ClipId clip);
    void selectClips(std::vector<ClipId> clips, ClipId current = {});       // current: for the editor, default: keep it if it is among them
    void clearSelection();                          // clips, points and time
    void dropPoints() { points.clear(); pointsOf = {}; }
    std::vector<ClipId> selectedClips() const;      // the ones that exist, from left to right and top to bottom
    ClipId firstOfSeveralMidi() const;              // empty unless at least two MIDI clips are selected

    // ---- Undo. Keys and the wheel change things in many small edits with the same key for merging. They are one step
    // until a moment passes without another one.
    void keepStepOpen(std::string key);
    bool isStepOpen(const std::string& key) const { return openFor_ > 0.0 && openStep_ == key; }
    void tick(double dt);                           // closes it

    // ---- Words
    std::string position(double tick) const { return index.tempo().format(static_cast<Tick>(std::llround(std::max(0.0, tick)))); }      // "5.1.1"
    std::string length(Tick from, Tick to) const;   // "4 bars", "2 beats", "1.250 beats"
    const Theme& theme() const noexcept { return *ui.theme; }

private:
    std::string openStep_;
    double openFor_ = 0.0;                          // seconds
    ProjectPtr rowsOf_;
    const Project* proposed_ = nullptr;
};

}  // namespace bitlody::ui::arrange
