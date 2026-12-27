#pragma once
// What the parts of the piano roll share: the clip on show and its place in the song, the visible part, the grid,
// the selection, and what the rows are called. Views draw from it; gestures change the song through a Stroke
// (Stroke.h), menus and keys through the functions in Actions.h.
#include "core/Model.h"
#include "core/TempoMap.h"
#include "engine/Engine.h"
#include "ui/UiContext.h"
#include "ui/pianoroll/Audition.h"
#include "ui/pianoroll/Axis.h"
#include "ui/pianoroll/ClipFrame.h"
#include "ui/pianoroll/Grid.h"
#include "ui/pianoroll/NoteMotion.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace bitlody::ui::roll {

class Stroke;
struct ChordShape;

bool playsDrums(const Track& track);                            // its instrument gives the keys names of their own

// A note where it is seen. In a loop every note is seen once per pass.
struct Shown {
    const Note* note = nullptr;
    int pass = 0;
    Tick start = 0;                     // in the song
    Tick length = 0;                    // in a loop at most up to the end of the pass
    bool heard = true;                  // inside of the clip
    Tick end() const noexcept { return start + length; }
    bool contains(double tick, double minimum) const noexcept {
        return tick >= static_cast<double>(start) && tick < static_cast<double>(start) + std::max(minimum, static_cast<double>(length));
    }
};

class Roll {
public:
    static constexpr float kLeastRow = 6.0f, kMostRow = 24.0f, kUsualRow = 19.5f;       // height of a row

    explicit Roll(UiContext& context);

    UiContext& ui;

    // ---- The clip. Pointers are good until the next refresh().
    bool refresh();                                             // reads song and editor state again; true when another clip is on show
    const Project& song() const noexcept { return *song_; }
    const Clip* clip() const noexcept { return clip_; }         // null: nothing to edit
    const Track* track() const noexcept { return track_; }      // also of an audio clip
    bool isAudio() const noexcept { return audio_; }            // an audio clip is selected
    ClipId clipId() const noexcept { return clip_ != nullptr ? clip_->id : ClipId{}; }
    const std::vector<Note>& notes() const noexcept { return clip_ != nullptr ? clip_->midi->notes : kNoNotes; }
    const Note* find(NoteId id) const noexcept;
    const ClipFrame& frame() const noexcept { return frame_; }
    const TempoMap& tempo() const noexcept { return tempo_; }
    Tick room() const noexcept { return room_; }                // where the next clip of the track begins
    // New notes can be put here: in a loop only inside of the clip, otherwise the clip grows up to the next one.
    bool isFree(double tick) const noexcept { return clip_ != nullptr && tick >= static_cast<double>(frame_.start) && tick < static_cast<double>(frame_.loops ? frame_.end : room_); }
    int colorIndex() const noexcept { return clip_ == nullptr ? 0 : !multiClip() && clip_->color >= 0 ? clip_->color : track_->color; }

    // A joint view follows the MIDI clips in the arrangement selection. Only clip() accepts new notes.
    struct Part {
        const Track* track;
        const Clip* clip;
        ClipFrame frame;
        Tick longest;
    };
    bool clipsChanged() const { return selectedClips_ != ui.editor().clips; }
    bool multiClip() const noexcept { return !parts_.empty(); }
    const std::vector<Part>& participants() const noexcept { return parts_; }
    bool participates(ClipId id) const { return multiClip() && members_.contains(id); }
    void switchClip(ClipId id);
    Tick firstTick() const noexcept { return first_; }
    Tick lastTick() const noexcept { return last_; }
    // Even a very short note occupies two pixels after its one-pixel left inset.
    double minimumHitTicks() const noexcept { return multiClip() ? 3.0 / time.scale() : 0.0; }

    // Calls fn(const Shown&) for every note that touches [from, to) of the song, pass by pass.
    template <class Fn>
    void visit(double from, double to, Fn&& fn) const;
    template <class Fn>
    static void visitPart(const Part& part, double from, double to, Fn&& fn);

    // ---- What is visible. `time` runs over the song in ticks; `rows` from the top: 128 - pitch is the upper edge of a key.
    Axis time, rows;
    void setSize(double width, double height);
    void fit(bool smooth);                                      // the whole clip, but at most eight bars, with its notes in the middle
    void showAll(bool smooth);                                  // everything there is
    float rowTop(int pitch) const noexcept { return rows.toView(127.0 - pitch); }
    float rowTop(double pitch) const noexcept { return rows.toView(127.0 - pitch); }
    float rowHeight() const noexcept { return static_cast<float>(rows.scale()); }
    int pitchAt(double row) const noexcept { return std::clamp(127 - static_cast<int>(std::floor(row)), 0, 127); }
    void revealNotes(const std::vector<NoteId>& ids, bool smooth = true);

    // ---- Grid
    Grid grid;
    // Shift turns snapping around while something is dragged.
    bool snaps(juce::ModifierKeys mods) const noexcept { return ui.session.editor().snap != mods.isShiftDown(); }

    // ---- Selection. Single-clip tools only see the sorted ids in the writing clip.
    const std::vector<NoteId>& selection() const noexcept { return selection_; }
    bool isSelected(NoteId id) const noexcept { return !selection_.empty() && std::binary_search(selection_.begin(), selection_.end(), id); }
    bool jointSelection() const noexcept { return multiClip() && !ui.editor().jointSelection().empty(); }
    bool hasSelection() const noexcept { return !selection_.empty() || jointSelection(); }
    bool isSelected(ClipId owner, NoteId id) const noexcept;
    void selectOwned(NotesByClip selection);
    void select(std::vector<NoteId> ids);
    void readSelection();
    std::vector<Note> selectedNotes() const;                    // as they are now, by start
    std::optional<Shown> noteAt(double tick, int pitch) const;  // the one on top
    // What an operation works on: the note that was grabbed, with all others if it is one of the selected.
    std::vector<NoteId> withSelection(NoteId id) const { return isSelected(id) ? selection_ : std::vector<NoteId>{id}; }

    // ---- Pitches
    bool isDrums() const noexcept { return drums_; }
    bool wantsScale() const noexcept { return scale_; }          // as set by the user
    bool highlightsScale() const noexcept { return scale_ && !drums_; }
    void setHighlight(bool on);
    bool inKey(int pitch) const noexcept { return inKey_[static_cast<std::size_t>(floorMod(pitch, 12))]; }
    bool isRoot(int pitch) const noexcept { return floorMod(pitch - song_->key.root, 12) == 0; }
    const std::string& rowName(int pitch) const noexcept { return names_[static_cast<std::size_t>(std::clamp(pitch, 0, 127))]; }     // "C4", or what a drum is called
    bool hasRowNames() const noexcept { return named_.any(); }                                    // drums: what the rows play
    bool isNamed(int pitch) const noexcept { return named_[static_cast<std::size_t>(std::clamp(pitch, 0, 127))]; }
    bool keepsScale() const noexcept { return ui.session.editor().scaleSnap && !drums_; }
    int allowed(int pitch) const;                               // the pitch, or the nearest one in the scale while only those are wanted

    // ---- Sound
    Audition audition;
    // Whether drawing and moving should be heard: not while the song plays, it would only disturb.
    bool wantsToHear() const { return ui.session.editor().auditionNotes && !transport.playing; }
    void hear(const Audition::Notes& notes, double seconds = 0.0);
    TransportInfo transport;                                    // of this frame
    std::uint32_t loopPass = 0;                                 // how often the loop has come round since the song was started
    bool willSound(const Shown& note) const noexcept;           // false when the dice of a note with a chance say no in this pass
    bool followPaused = false;                                  // the user looks elsewhere while the song plays

    // ---- Editing
    Stroke* stroke = nullptr;                                   // the gesture that is changing notes right now
    bool brush = false;                                         // the pencil paints: a note in every grid cell it passes
    const ChordShape* stamp = nullptr;                          // the pencil sets whole chords
    bool stampStays = false;                                    // ... until told otherwise, not just once
    void drawWith(Tick length, int velocity);                   // the next new notes get these
    Json generated;                                             // what the generator was asked last, to try it with another seed

    // ---- Picture
    NoteMotion motion;
    NoteId hovered;                                             // the note under the pointer, also when it is over a lane
    int hoveredPitch = -1;                                      // the row under the pointer
    double snapLine = 0.0;                                      // the grid line something has just gone to: it lights up
    Flash snapFlash{0.09f};
    void markLine(Tick song);
    bool gripped = false;                                       // a mouse button is held in the note area or a lane

private:
    void readClips();
    void readNames();
    void updateLimits();
    template <class Fn>
    static void visitNotes(const Clip& clip, const ClipFrame& frame, Tick longest, double from, double to, Fn&& fn);

    static const std::vector<Note> kNoNotes;
    ProjectPtr song_;
    TempoMap tempo_;
    const Clip* clip_ = nullptr;
    const Track* track_ = nullptr;
    bool audio_ = false, drums_ = false, scale_ = true;
    ClipFrame frame_;
    std::vector<ClipId> selectedClips_;
    std::unordered_set<ClipId> members_;
    std::vector<Part> parts_;                                   // in track order, including the write target
    Tick first_ = 0, last_ = 0, low_ = 0, high_ = 0;            // joint clip bounds, then bounds including trimmed notes
    Tick room_ = 0;
    Tick longest_ = 0;                                          // longest note of the clip: how far back visit() has to look
    std::vector<NoteId> selection_;
    std::array<bool, 12> inKey_{};
    std::array<std::string, 128> names_;
    std::bitset<128> named_;                                    // rows with a name of their own
    std::shared_ptr<const Device> namedAfter_;                  // instrument the names were read from
    bool namesChinese_ = false;
    int namesKey_ = -1;
    Tick line_ = -1;

    struct Place { double start = 0.0, scale = 0.0, top = 0.0, row = 0.0; };    // start: from the start of the clip
    std::map<ClipId, Place> places_;                            // where each clip was looked at last
    Place jointPlace_;                                         // absolute time, for reopening the same selection
    std::weak_ptr<const Project> jointSong_;
    std::vector<ClipId> jointClips_;
    double singleRow_ = kUsualRow;                             // before fitting all selected voices
    ClipId placed_;
    Tick placedStart_ = 0, placedOrigin_ = 0;                   // of that clip, as of the last refresh()
    bool pending_ = true;                                       // fit as soon as the size is known
};

template <class Fn>
void Roll::visit(double from, double to, Fn&& fn) const {
    if (clip_ != nullptr) visitNotes(*clip_, frame_, longest_, from, to, fn);
}

template <class Fn>
void Roll::visitPart(const Part& part, double from, double to, Fn&& fn) {
    if (static_cast<double>(part.frame.start) >= to || static_cast<double>(part.frame.end) <= from) return;
    // Only the write target shows trimmed content. Other voices stop where playback would stop.
    visitNotes(*part.clip, part.frame, part.longest, from, to, [&](Shown s) {
        if (!s.heard) return;
        s.length = std::min(s.length, part.frame.end - s.start);
        fn(s);
    });
}

template <class Fn>
void Roll::visitNotes(const Clip& clip, const ClipFrame& frame, Tick longest, double from, double to, Fn&& fn) {
    const auto& notes = clip.midi->notes;
    if (notes.empty()) return;
    const Tick first = static_cast<Tick>(std::floor(from)), last = static_cast<Tick>(std::ceil(to));
    const int passes = frame.passes();
    for (int pass = frame.loops ? frame.passAt(first) : 0; pass < passes; ++pass) {
        const Tick base = frame.base(pass);
        if (base >= last) break;
        const Tick lowest = first - base - longest;
        auto it = std::lower_bound(notes.begin(), notes.end(), lowest, [](const Note& n, Tick start) { return n.start < start; });
        for (; it != notes.end(); ++it) {
            const Tick start = base + it->start;
            if (start >= last || (frame.loops && it->start >= frame.span)) break;
            const Tick length = frame.loops ? std::min(it->length, frame.span - it->start) : it->length;
            if (start + length <= first) continue;
            Shown s;
            s.note = &*it;
            s.pass = pass;
            s.start = start;
            s.length = length;
            s.heard = frame.heardAt(start);
            if (frame.loops && !s.heard) continue;             // cut off at the start or the end of the clip
            fn(s);
        }
    }
}

}  // namespace bitlody::ui::roll
