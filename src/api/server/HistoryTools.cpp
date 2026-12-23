#include "api/server/HistoryTools.h"

#include "core/Diff.h"

#include <algorithm>
#include <functional>
#include <set>
#include <utility>

namespace bitlody::server {

const Turn* HistoryNotes::turnOf(const HistoryEntry& entry) const {
    const auto it = std::find_if(turns.begin(), turns.end(), [&](const Turn& t) { return t.contains(entry); });
    return it == turns.end() ? nullptr : &*it;
}

Turn* HistoryNotes::openTurn(const Actor& actor) {
    const auto it = std::find_if(turns.begin(), turns.end(), [&](const Turn& t) { return t.open && t.actor == actor; });
    return it == turns.end() ? nullptr : &*it;
}

const Checkpoint* HistoryNotes::checkpoint(const std::string& name) const {
    // The newest one: making a checkpoint again moves the name.
    const auto it = std::find_if(checkpoints.rbegin(), checkpoints.rend(), [&](const Checkpoint& c) { return c.name == name; });
    return it == checkpoints.rend() ? nullptr : &*it;
}

std::vector<HistoryStep> historySteps(const Document& document, const HistoryNotes& notes) {
    const auto& history = document.history();
    std::vector<HistoryStep> steps;
    for (std::size_t i = 0; i < history.size(); ++i) {
        const Turn* turn = notes.turnOf(history[i]);
        if (i > 0 && !steps.empty() && i != document.historyPosition()) {       // a step is applied or undone as a whole
            const HistoryEntry &previous = history[i - 1], &entry = history[i];
            const bool sameTurn = turn && turn == steps.back().turn;
            const bool burst = !turn && !steps.back().turn && entry.actor.isAi() && entry.actor == previous.actor && entry.time - previous.time < kBurstSeconds
                               && notes.reverts.count(entry.id) == 0 && notes.reverts.count(previous.id) == 0;
            if (sameTurn || burst) {
                ++steps.back().count;
                continue;
            }
        }
        steps.push_back({i, 1, turn});
    }
    return steps;
}

std::string labelOf(const Document& document, const HistoryStep& step) {
    if (step.turn && !step.turn->label.empty()) return step.turn->label;
    const std::string first = document.history()[step.first].label;
    return step.count == 1 ? first : first + " and " + std::to_string(step.count - 1) + " more";
}

std::vector<bool> liveEntries(const Document& document, const HistoryNotes& notes) {
    const auto& history = document.history();
    std::vector<bool> live(history.size(), false);
    std::set<std::uint64_t> takenBack;
    // From the newest to the oldest, because an entry that was taken back itself takes nothing back.
    for (std::size_t i = document.historyPosition(); i-- > 0;) {
        if (takenBack.count(history[i].id) != 0) continue;
        live[i] = true;
        if (const auto it = notes.reverts.find(history[i].id); it != notes.reverts.end()) takenBack.insert(it->second.begin(), it->second.end());
    }
    return live;
}

std::vector<std::size_t> latestEdits(const Document& document, const HistoryNotes& notes, const Actor& actor, int count) {
    const auto& history = document.history();
    const auto live = liveEntries(document, notes);
    std::vector<std::size_t> found;
    for (std::size_t i = document.historyPosition(); i-- > 0 && static_cast<int>(found.size()) < count;)
        if (live[i] && history[i].actor == actor && notes.reverts.count(history[i].id) == 0) found.push_back(i);
    return found;
}

namespace {

// Applies on top of `mine` what changed from `base` to `theirs`; what `mine` changed itself wins.
Result<Project> applyBelow(const Project& base, const Project& mine, const Project& theirs, std::vector<std::string>& kept) {
    // mergeProjects() lets its third argument win, and here the later work has to: so the two sides are swapped.
    auto merged = mergeProjects(base, theirs, mine, &kept);
    if (merged) carrySessionState(mine, *merged);
    return merged;
}

}  // namespace

Result<TakenBack> takeBack(Document& document, HistoryNotes& notes, std::vector<std::size_t> positions, const EditInfo& info) {
    std::sort(positions.begin(), positions.end(), std::greater<>());
    positions.erase(std::unique(positions.begin(), positions.end()), positions.end());
    TakenBack out;
    out.before = document.snapshot();

    bool last = !positions.empty();
    for (std::size_t i = 0; i < positions.size(); ++i) last = last && positions[i] + i + 1 == document.historyPosition();
    if (last) {
        for (std::size_t i = 0; i < positions.size(); ++i)
            if (!document.undo()) return makeError("busy", "The history cannot be changed in the middle of another edit.");
        out.plainUndo = true;
        out.after = document.snapshot();
        return out;
    }

    Project song = *out.before;
    std::vector<std::uint64_t> ids;
    for (const std::size_t i : positions) {
        if (i >= document.historyPosition()) return makeError("not_applied", "This step is already undone.");
        const HistoryEntry& e = document.history()[i];
        auto without = applyBelow(*e.after, song, *e.before, out.kept);
        if (!without) return without.error();
        song = std::move(*without);
        ids.push_back(e.id);
    }
    if (diffProjects(*out.before, song).empty()) return makeError("nothing_to_do", "Nothing is left of this edit in the song: later edits have replaced it, or it was taken back before.");
    if (auto r = document.edit(info, [&](Project& p) -> Result<void> { p = std::move(song); return {}; }); !r) return r.error();
    if (document.historyPosition() > 0) notes.reverts[document.history()[document.historyPosition() - 1].id] = std::move(ids);
    out.after = document.snapshot();
    return out;
}

Result<TakenBack> restoreCheckpoint(Document& document, const Checkpoint& checkpoint, const EditInfo& info) {
    TakenBack out;
    out.before = document.snapshot();
    Project song = *checkpoint.state;
    if (info.actor.isAi())      // an AI goes back over its own work, never over that of others
        for (std::size_t i = 0; i < document.historyPosition(); ++i) {
            const HistoryEntry& e = document.history()[i];
            if (e.id <= checkpoint.entry || e.actor == info.actor) continue;
            auto merged = mergeProjects(*e.before, song, *e.after, &out.kept);
            if (!merged) return merged.error();
            song = std::move(*merged);
        }
    carrySessionState(*out.before, song);
    if (diffProjects(*out.before, song).empty()) return makeError("nothing_to_do", "The song is already as it was at \"" + checkpoint.name + "\".");
    if (auto r = document.edit(info, [&](Project& p) -> Result<void> { p = std::move(song); return {}; }); !r) return r.error();
    out.after = document.snapshot();
    return out;
}

bool undoStep(Document& document, const HistoryNotes& notes, HistoryStep* done) {
    if (!document.canUndo() || document.inGroup()) return false;
    HistoryStep step;
    for (const auto& s : historySteps(document, notes))
        if (s.first < document.historyPosition()) step = s;
    for (std::size_t i = 0; i < step.count; ++i) document.undo();
    if (done) *done = step;
    return true;
}

bool redoStep(Document& document, const HistoryNotes& notes, HistoryStep* done) {
    if (!document.canRedo() || document.inGroup()) return false;
    for (const auto& s : historySteps(document, notes))
        if (s.first == document.historyPosition()) {
            for (std::size_t i = 0; i < s.count; ++i) document.redo();
            if (done) *done = s;
            return true;
        }
    return false;
}

}  // namespace bitlody::server
