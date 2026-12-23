#pragma once
// Undo for a song that several hands work on. Document keeps a plain list of entries; these functions
// group what an AI did in one go into one step, and take back single entries from the middle of the list
// while everything that came later stays.
#include "core/Document.h"
#include "core/Result.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace bitlody::server {

// Several calls of one AI under one name, one step for undo. All entries by `actor` with an id above
// `after` belong to it, up to `until` once it is closed.
struct Turn {
    std::string id;                         // "u3"
    std::string label;                      // "busier bass"
    Actor actor;
    std::uint64_t after = 0, until = 0;
    bool open = true;
    double lastUsed = 0.0;

    bool contains(const HistoryEntry& e) const { return e.actor == actor && e.id > after && (open || e.id <= until); }
};

struct Checkpoint {
    std::string name;
    double time = 0.0;
    std::uint64_t entry = 0;                // the newest history entry at that time
    ProjectPtr state;
};

// What Document does not know about its entries. One for the song, one for each proposal.
struct HistoryNotes {
    std::vector<Turn> turns;
    std::vector<Checkpoint> checkpoints;
    std::map<std::uint64_t, std::vector<std::uint64_t>> reverts;    // entry -> the entries it took back
    int nextTurn = 1;

    const Turn* turnOf(const HistoryEntry& entry) const;
    Turn* openTurn(const Actor& actor);
    const Checkpoint* checkpoint(const std::string& name) const;
};

// One entry, or the neighbouring entries of one turn. AIs that never open a turn still leave one step
// behind when their calls follow each other quickly.
struct HistoryStep {
    std::size_t first = 0, count = 1;       // in Document::history()
    const Turn* turn = nullptr;
};
inline constexpr double kBurstSeconds = 20.0;
std::vector<HistoryStep> historySteps(const Document& document, const HistoryNotes& notes);
std::string labelOf(const Document& document, const HistoryStep& step);     // "Write notes and 3 more"

// Which applied entries still have an effect: not undone, and not taken back by a later entry.
std::vector<bool> liveEntries(const Document& document, const HistoryNotes& notes);
// Positions in history() of the newest `count` live entries by `actor`, newest first. Entries that only
// took something back are left out, so that asking twice reaches two different edits.
std::vector<std::size_t> latestEdits(const Document& document, const HistoryNotes& notes, const Actor& actor, int count);

struct TakenBack {
    ProjectPtr before, after;
    bool plainUndo = false;                 // they were the last ones: redo brings them back
    std::vector<std::string> kept;          // what stayed because later work builds on it
};
// Takes back the entries at these positions. Later work wins where both changed the same thing.
Result<TakenBack> takeBack(Document& document, HistoryNotes& notes, std::vector<std::size_t> positions, const EditInfo& info);

// Goes back to a checkpoint as a new, undoable edit. What others than `actor` did since then is kept.
Result<TakenBack> restoreCheckpoint(Document& document, const Checkpoint& checkpoint, const EditInfo& info);

// Undoes the last step, or redoes the next one. False when there is none.
bool undoStep(Document& document, const HistoryNotes& notes, HistoryStep* done = nullptr);
bool redoStep(Document& document, const HistoryNotes& notes, HistoryStep* done = nullptr);

}  // namespace bitlody::server
