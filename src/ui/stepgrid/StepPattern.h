#pragma once
// A MIDI clip seen as a step pattern: how its content is cut into steps, what every step holds, and the changes that
// the grid, the value lane and the menus of the rows make. Nothing here draws or knows the window.
//
// The first step begins where the content of the clip is heard first: at its offset, or at 0 when it loops. A note
// belongs to the step in which it starts. One that comes less than an eighth of a step early counts for the next step,
// because that is where people hear it; the last of eight repeats still belongs to its own. Its exact start is kept, and StepTable tells it, so that the grid can show it.
//
// The changes work on the content of a clip and belong into edit::editNotes():
//
//     edit::editNotes(p, clip, [&](MidiContent& m) { return steps::put(m, layout, pitch, column, {100}); });
#include "core/Edit.h"
#include "core/Model.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace bitlody::ui::stepgrid {

// ------------------------------------------------------------------------------------------- columns
struct StepLayout {
    Tick origin = 0;                    // content position of the first step
    Tick span = 0;                      // length of the pattern
    Tick step = kTicks16th;

    int columns() const noexcept { return span <= 0 ? 0 : static_cast<int>((span + step - 1) / step); }
    Tick startOf(int column) const noexcept { return origin + step * column; }
    Tick end() const noexcept { return origin + span; }
    int columnOf(Tick contentStart) const noexcept;             // -1: the clip does not play a note that starts there
    friend bool operator==(const StepLayout& a, const StepLayout& b) noexcept { return a.origin == b.origin && a.span == b.span && a.step == b.step; }
};
StepLayout layoutOf(const Clip& clip, Tick step) noexcept;

// The content position that a clip plays at a place in the song; nothing when the place is outside of the clip.
std::optional<double> contentAt(const Clip& clip, double songTick) noexcept;

// ------------------------------------------------------------------------------------------- lengths
struct StepSize {
    Tick ticks;
    const char* id;                     // as the grid shortcuts name it: "16", "16t"
    const char* name;                   // "1/16", "1/16T"
    bool triplet;
};
const std::vector<StepSize>& stepSizes();                       // from long to short, the triplets behind the straight ones
const StepSize& stepSize(std::string_view id) noexcept;         // unknown: 1/16
// The straight or triplet 1/8, 1/16 or 1/32 on which most notes of a clip start.
const StepSize& bestStepSize(const Clip& clip) noexcept;

// -------------------------------------------------------------------------------------------- content
struct Step {
    int column = 0;
    std::uint32_t note = 0;             // its first note, as an index into MidiContent::notes
    int hits = 0;                       // how many notes start here; more than one and even: a repeat
    int velocity = 0, chance = 100;     // of the first note
    Tick start = 0;                     // of the first note
    Tick end = 0;                       // of the last one
    bool even = true;                   // the notes divide the step into equal parts
    bool muted = false;                 // all of them
};

// What is in every row, sorted by column. Built again when the notes or the layout changed.
class StepTable {
public:
    static constexpr int kNoRow = -1;
    using RowOfPitch = std::array<std::int16_t, 128>;           // kNoRow: the pitch has no row

    void build(const Clip& clip, const StepLayout& layout, const RowOfPitch& rowOfPitch, int rows);
    void clear();

    int rows() const noexcept { return static_cast<int>(rows_.size()); }
    const std::vector<Step>& row(int row) const { return rows_[static_cast<std::size_t>(row)]; }
    const Step* find(int row, int column) const noexcept;       // null: dark
    bool isMuted(int row) const noexcept;                       // it has notes and all of them are muted

    // Calls fn(const Note&) for every note of a step.
    template <class Fn>
    void visitNotes(const Step& step, const StepLayout& layout, Fn&& fn) const {
        const auto& notes = content_->notes;
        const int pitch = notes[step.note].pitch;
        for (std::size_t i = step.note, left = static_cast<std::size_t>(step.hits); i < notes.size() && left > 0; ++i)
            if (notes[i].pitch == pitch && layout.columnOf(notes[i].start) == step.column) {
                fn(notes[i]);
                --left;
            }
    }

private:
    Cow<MidiContent> content_;                                  // keeps the notes that `Step::note` points to
    std::vector<std::vector<Step>> rows_;
};

// -------------------------------------------------------------------------------------------- changes
namespace steps {

struct NewStep {
    int velocity = 100;
    bool muted = false;
};
// Adds a note of one step. A longer note of the same pitch that is still sounding there ends at the new one. Does
// nothing when the step is lit already.
Result<void> put(MidiContent& content, const StepLayout& layout, int pitch, int column, const NewStep& options);
Result<void> clear(MidiContent& content, const StepLayout& layout, int pitch, int column);

// What the value lane edits. All notes of a step get the same value.
enum class Value { velocity, chance, repeats };
inline constexpr int kMostRepeats = 8;
int valueOf(const Step& step, Value value) noexcept;
int limited(Value value, int number) noexcept;
int standard(Value value) noexcept;
Result<void> set(MidiContent& content, const StepLayout& layout, int pitch, int column, Value value, int number);

// ---- A whole row. Only notes that the clip plays are touched.
Result<void> clearRow(MidiContent& content, const StepLayout& layout, int pitch);
Result<void> fillRow(MidiContent& content, const StepLayout& layout, int pitch, int every, const NewStep& options);    // replaces what was there
Result<void> setRowMuted(MidiContent& content, int pitch, bool muted);
// Moves by whole steps; what leaves at one end comes back at the other. Pitch -1: all rows.
Result<void> rotate(MidiContent& content, const StepLayout& layout, int pitch, int by);

struct Euclid {
    int hits = 4, length = 16, rotation = 0;        // the figure of `length` steps repeats up to the end of the pattern
};
std::vector<bool> figureOf(const Euclid& euclid);   // 3 hits in 8 steps: x--x--x-, as music::euclid() deals them out
Result<void> euclid(MidiContent& content, const StepLayout& layout, int pitch, const Euclid& euclid, const NewStep& options);

// New hits, more likely on strong beats. density 0..1; another seed is another try.
Result<void> randomise(MidiContent& content, const StepLayout& layout, int pitch, double density, std::uint32_t seed, const NewStep& options);
Result<void> randomiseVelocity(MidiContent& content, const StepLayout& layout, int pitch, int range, std::uint32_t seed);

// Notes relative to the start of the pattern, to put them somewhere else.
std::vector<Note> copyRow(const MidiContent& content, const StepLayout& layout, int pitch);
Result<void> pasteRow(MidiContent& content, const StepLayout& layout, int pitch, const std::vector<Note>& notes);

// ---- The whole pattern
// Changes how long the pattern is: the loop of a looped clip, otherwise the clip. Notes beyond the end stay in the
// content and come back when it gets longer again.
Result<void> setLength(Project& project, ClipId clip, Tick length);
// Twice as long, with the second half like the first.
Result<void> doubleLength(Project& project, ClipId clip);

}  // namespace steps
}  // namespace bitlody::ui::stepgrid
