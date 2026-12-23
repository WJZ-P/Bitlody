#pragma once
// Changes to notes that take some musical judgement: humanising a part the way it is played, thinning it
// out, arpeggios. Plain arithmetic on notes is in core/Edit.h.
//
// `place` tells where the content sits in the song, which decides what is on a beat.
#include "core/Edit.h"
#include "music/NoteText.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace bitlody::cmd {

enum class PartRole { drums, bass, chords, lead };
const char* toString(PartRole) noexcept;
std::optional<PartRole> parsePartRole(std::string_view) noexcept;
PartRole guessRole(const std::vector<Note>& notes, bool drums);

// Moves and shapes notes like a player of that part would: what carries the beat stays close to the grid, the
// backbeat comes a little late, hats and ghost notes are loose, and notes between the beats get softer when all of
// them were equally loud. `amount` 0..1; 1 is loose playing, at most about 15 ms off. Same seed, same result.
Result<void> humanizePart(MidiContent& content, const edit::NoteIds& which, PartRole role, const music::NotePlace& place, double amount, std::uint32_t seed);
// A seed made of the notes themselves: repeatable, but different after every change.
std::uint32_t seedOf(const MidiContent& content, const edit::NoteIds& which) noexcept;

// The notes to leave out so that a share of them (0..1) remains: in every bar those that carry the rhythm least.
// Notes for which `keep` says true at their song position always stay.
edit::NoteIds lightest(const MidiContent& content, const edit::NoteIds& which, double share, const music::NotePlace& place, const std::function<bool(Tick)>& keep = {});

enum class ArpOrder { up, down, upDown, random, played };
struct Arpeggio {
    ArpOrder order = ArpOrder::up;
    Tick step = kTicks16th;
    double gate = 0.8;                  // sounding part of each step
    int octaves = 1;
    std::uint32_t seed = 1;             // for the random order
};
// Replaces chords by their notes one after the other, for as long as each chord sounds. The new notes have no ids.
std::vector<Note> arpeggiated(std::vector<Note> chords, const Arpeggio& options);

}  // namespace bitlody::cmd
