#pragma once
// What the parts of the step grid share: which clip is shown, its rows and steps, the part of the pattern that is on
// screen, the selected row, and the way changes get into the song.
//
// The panel calls refresh() once per frame, and whoever has changed the song calls it to go on with the new state. It
// compares a few numbers and does nothing as long as the song stays the same.
#include "ui/UiContext.h"
#include "ui/View.h"
#include "ui/stepgrid/StepPattern.h"
#include "ui/stepgrid/StepRows.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bitlody::ui::stepgrid {

// One movement of the mouse, or one click, that changes the song: a single step for undo, and cancel() takes it back.
class SongGesture {
public:
    explicit SongGesture(UiContext& context) : ui_(context) {}
    ~SongGesture() { end(); }
    SongGesture(const SongGesture&) = delete;
    SongGesture& operator=(const SongGesture&) = delete;

    // The first edit names the step in the undo history.
    Result<void> edit(const std::string& label, const std::function<Result<void>(Project&)>& fn) {
        if (!std::exchange(open_, true)) ui_.doc().beginGroup(EditInfo(label));
        applying_ = true;
        auto done = ui_.doc().edit(EditInfo(label), fn);
        applying_ = false;
        return done;
    }
    void end() { if (std::exchange(open_, false)) ui_.doc().endGroup(); }
    void cancel() { if (std::exchange(open_, false)) ui_.doc().cancelGroup(); }
    bool isOpen() const noexcept { return open_; }
    bool isApplying() const noexcept { return applying_; }      // the change that is being told right now is its own

private:
    UiContext& ui_;
    bool open_ = false, applying_ = false;
};

// Which columns are on screen. Patterns that are too long for the width are cut into pages of whole bars.
class StepPager {
public:
    // width: of the cells. zoom: 0 shows as much as fits, every step more halves the page.
    void lay(int columns, int columnsPerBar, float width, int zoom = 0) noexcept;

    int columns() const noexcept { return columns_; }
    int perPage() const noexcept { return perPage_; }
    int pages() const noexcept { return perPage_ > 0 ? std::max(1, (columns_ + perPage_ - 1) / perPage_) : 1; }
    int page() const noexcept { return page_; }                             // where it is going
    int pageOf(int column) const noexcept { return perPage_ > 0 ? column / perPage_ : 0; }
    void go(int page, bool smooth) noexcept;

    float cell() const noexcept { return cell_; }                           // width of a column
    float xOf(double column) const noexcept { return static_cast<float>(column - shift_.value()) * cell_; }      // from the left edge of the cells
    int columnAt(float x) const noexcept;                                   // may be outside of the pattern
    int first() const noexcept { return std::max(0, static_cast<int>(std::floor(shift_.value()))); }
    int last() const noexcept;                                              // of those that are at least partly visible
    float width() const noexcept { return static_cast<float>(std::min(perPage_, columns_)) * cell_; }

    bool moving() const noexcept { return shift_.moving(); }
    bool step(double dt) noexcept { return shift_.step(dt); }
    void finish() noexcept { shift_.snap(shift_.target()); }

private:
    int columns_ = 0, perPage_ = 16, page_ = 0;
    float cell_ = 24.0f;
    Spring shift_{0.0f, 0.16f, 0.9f};                                       // in columns
};

class StepModel {
public:
    explicit StepModel(UiContext& context);
    ~StepModel();
    StepModel(const StepModel&) = delete;
    StepModel& operator=(const StepModel&) = delete;

    UiContext& ui;

    // ---- What is shown
    enum class Content { nothing, audio, emptyTrack, pattern };
    void refresh();
    std::uint64_t changes() const noexcept { return changes_; } // another number after everything that is different
    Content content() const noexcept { return content_; }
    const Project& song() const noexcept { return *song_; }     // as of the last refresh(), like all of the following
    const Clip* clip() const noexcept { return clip_; }         // null unless there is a pattern
    const Track* track() const noexcept { return track_; }      // of the clip, or the selected one while there is no clip
    const StepRows& rows() const noexcept { return rows_; }
    std::uint64_t rowsRevision() const noexcept { return rowsRevision_; }       // another number: other rows, names or colours
    const StepLayout& layout() const noexcept { return layout_; }
    const StepTable& table() const noexcept { return table_; }
    double swing() const noexcept { return song_ ? song_->swing : 0.0; }
    StepPager pager;

    // ---- Beats and bars, counted from the bar lines of the song
    int columnsPerBar() const noexcept { return perBar_; }
    bool isOffBeat(int column) const noexcept;                  // in the second, fourth... beat of its bar
    bool startsBar(int column) const noexcept;
    bool startsBeat(int column) const noexcept;

    // ---- Choices of the user
    int row = 0;                                                // selected: its values are in the lane below
    steps::Value lane = steps::Value::velocity;
    bool usedOnly() const noexcept { return usedOnly_; }
    void setUsedOnly(bool on);
    const StepSize& size() const noexcept { return *size_; }
    bool isAutomaticSize() const;                               // taken from the notes, not chosen
    void setSize(std::string_view id);                          // remembered for this clip; empty: automatic

    // ---- Selected notes (EditorState::notes)
    bool isSelected(const Step& step) const noexcept;           // its first note
    bool hasSelection() const noexcept { return !selected_.empty(); }
    void select(std::vector<NoteId> notes);
    void addNotesOf(const Step& step, std::vector<NoteId>& to) const;

    // ---- Mute. A row without notes has nothing in the song that could be muted; it is remembered here for the next note.
    bool isRowMuted(int index) const;
    void setRowMuted(int index, bool muted);
    bool isSolo(int index) const noexcept { return index == soloRow_; }
    void toggleSolo(int index);                                 // all others are muted, and get back what they had

    // ---- Changing the notes of the clip. A change that leaves them as they are is none: undo should never seem to do
    // nothing.
    using Change = std::function<Result<void>(MidiContent&)>;
    SongGesture gesture{ui};
    void edit(const std::string& label, const Change& fn);      // all of them until gesture.end() are one step for undo
    void editNow(const std::string& label, const Change& fn);   // a step of its own
    // One step together with the others that have the same key, until Document::endGesture().
    void editMerged(const std::string& label, const std::string& key, const Change& fn);
    steps::NewStep newStep(int index) const;                    // with the velocity used last
    void openClip(ClipId id);                                   // shows another pattern

    // ---- Sound
    void audition(int index, int velocity);                     // a short hit, if the user wants to hear notes
    void hold(int index, int velocity);                         // until release()
    void release();
    void tickAudition();                                        // ends the short ones
    float levelOf(int index) const;                             // 0..1, how loud a pad of the drum machine is right now
    std::optional<double> playing() const;                      // the column that is heard now, with fractions
    bool isAudible() const;                                     // neither the clip nor its track is muted

private:
    std::optional<MidiContent> changed(const Change& fn) const;
    void adoptClip();
    bool read();
    void choose();
    void readClip(bool otherClip);
    void readSelection();
    Tick fromBar(int column) const noexcept;

    ProjectPtr song_;
    const Clip* clip_ = nullptr;
    const Track* track_ = nullptr;
    Content content_ = Content::nothing;
    StepRows rows_;
    std::uint64_t changes_ = 0, rowsRevision_ = 0;
    StepLayout layout_;
    StepTable table_;
    const StepSize* size_ = &stepSize("16");
    std::unordered_map<ClipId, std::string> sizes_;             // chosen by the user
    int perBar_ = 16;
    Tick bar_ = kTicksPerBeat * 4, beat_ = kTicksPerBeat, start_ = 0;       // start_: of the pattern, counted from a bar line
    bool usedOnly_ = false;

    // What the last refresh() has seen
    ClipId wanted_, shown_, editorClip_;
    TrackId editorTrack_;
    std::uint64_t revision_ = 0;
    bool chinese_ = true, stale_ = true, automatic_ = false;    // automatic_: the clip was picked here, not by the user

    std::vector<NoteId> selection_;                             // copy of EditorState::notes
    std::vector<std::uint32_t> selected_;                       // the same, sorted

    std::bitset<128> mutedRows_, mutedRowsBefore_;              // pitches, see isRowMuted()
    std::optional<int> solo_;                                   // pitch
    std::vector<std::uint32_t> mutedBefore_;                    // notes that were muted before the solo, sorted
    int soloRow_ = -1;

    struct Sounding { TrackId track; int pitch = 0; double until = 0.0; };
    void stop(const Sounding& note);
    std::vector<Sounding> sounding_;
    std::optional<Sounding> held_;
    Connection proposal_, editorChanged_;
};

}  // namespace bitlody::ui::stepgrid
