#include "api/server/AppState.h"
#include "api/server/Commands.h"
#include "api/server/Text.h"
#include "core/Diff.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace bitlody::server {

namespace {

std::uint64_t newestEntry(const Document& d) { return d.history().empty() ? 0 : d.history().back().id; }
std::string entryName(const HistoryEntry& e) { return "h" + std::to_string(e.id); }
std::string changeText(const Project& before, const Project& after) {
    const auto text = diffProjects(before, after).summary(before, after);
    return text.empty() ? "no visible change" : text;
}

Error withoutChange(Error e) {
    e.message = sayingNothingChanged(std::move(e.message));
    return e;
}

// Position in history() of "h12", or of all live entries of "u3".
Result<std::vector<std::size_t>> findEntries(const Document& d, const HistoryNotes& notes, const std::string& id) {
    std::uint64_t number = 0;
    const char *first = id.data() + 1, *last = id.data() + id.size();
    const bool readable = id.size() > 1 && (id[0] == 'h' || id[0] == 'u') && std::from_chars(first, last, number).ptr == last;
    if (!readable) return makeError("invalid_params", "id: \"" + id + "\" is no history entry like \"h12\" and no turn like \"u3\".", "history with action \"list\" shows them.");
    const auto live = liveEntries(d, notes);
    if (id[0] == 'h') {
        for (std::size_t i = 0; i < d.history().size(); ++i)
            if (d.history()[i].id == number) {
                if (i >= d.historyPosition()) return makeError("not_applied", id + " is undone at the moment.", "Action \"redo\" brings it back.");
                if (!live[i]) return makeError("not_applied", id + " was already taken back by a later step.");
                return std::vector<std::size_t>{i};
            }
        return makeError("not_found", "There is no history entry " + id + ".", d.history().empty() ? "Nothing has been edited yet." : "The history has " + entryName(d.history().front()) + " to " + entryName(d.history().back()) + ".");
    }
    const auto turn = std::find_if(notes.turns.begin(), notes.turns.end(), [&](const Turn& t) { return t.id == id; });
    if (turn == notes.turns.end()) return makeError("not_found", "There is no turn " + id + ".", "history with action \"list\" shows them.");
    std::vector<std::size_t> positions;
    for (std::size_t i = 0; i < d.historyPosition(); ++i)
        if (live[i] && turn->contains(d.history()[i]) && notes.reverts.count(d.history()[i].id) == 0) positions.push_back(i);
    if (positions.empty()) return makeError("nothing_to_do", "Turn " + id + " has no edit that is still in the song.");
    return positions;
}

void closeTurn(HistoryNotes& notes, Turn& turn, std::uint64_t newest) {
    turn.open = false;
    turn.until = newest;
    if (newest == turn.after) {         // nothing happened in it
        const std::string id = turn.id;
        notes.turns.erase(std::remove_if(notes.turns.begin(), notes.turns.end(), [&](const Turn& t) { return t.id == id; }), notes.turns.end());
    }
}

// --------------------------------------------------------------------------------------- the actions
CommandResult list(const Document& d, const HistoryNotes& notes, const Actor& reader, int count) {
    const auto live = liveEntries(d, notes);
    std::string text = "rev " + std::to_string(d.revision()) + ", " + counted(static_cast<std::int64_t>(d.historyPosition()), "edit") + (d.canRedo() ? " and " + std::to_string(d.history().size() - d.historyPosition()) + " undone" : "")
                       + ", newest first\n";
    Json entries = Json::array();
    for (std::size_t i = d.history().size(); i-- > 0 && static_cast<int>(entries.size()) < count;) {
        const HistoryEntry& e = d.history()[i];
        const Turn* turn = notes.turnOf(e);
        const char* state = i >= d.historyPosition() ? "undone" : live[i] ? "applied" : "taken_back";
        const std::string change = changeText(*e.before, *e.after);
        text += entryName(e) + " " + clockTime(e.time) + " " + whoText(e.actor, reader) + (turn ? " in " + turn->id : "") + ": " + e.label + " | " + change + (i >= d.historyPosition() ? " (undone)" : live[i] ? "" : " (taken back)") + "\n";
        entries.push_back({{"id", entryName(e)}, {"label", e.label}, {"by", e.actor.kind == Actor::Kind::user ? "user" : e.actor.name}, {"ai", e.actor.isAi()}, {"time", e.time}, {"change", change}, {"state", state}, {"turn", turn ? Json(turn->id) : Json()}});
    }
    if (d.history().size() > entries.size()) text += "... " + std::to_string(d.history().size() - entries.size()) + " older\n";
    Json turns = Json::array(), checkpoints = Json::array();
    for (const auto& t : notes.turns) {
        text += "turn " + t.id + " \"" + t.label + "\" by " + whoText(t.actor, reader) + (t.open ? ", open" : "") + "\n";
        turns.push_back({{"id", t.id}, {"label", t.label}, {"by", t.actor.name}, {"open", t.open}});
    }
    for (const auto& c : notes.checkpoints) {
        text += "checkpoint \"" + c.name + "\" " + clockTime(c.time) + "\n";
        checkpoints.push_back({{"name", c.name}, {"time", c.time}});
    }
    text.pop_back();
    return answer(std::move(text), {{"entries", std::move(entries)}, {"turns", std::move(turns)}, {"checkpoints", std::move(checkpoints)}});
}

CommandResult undoOwn(CommandContext& context, AppState& state, const HistoryNotes& notes, int count) {
    if (context.actor.kind == Actor::Kind::user) {      // people take back whatever came last
        HistoryStep step;
        if (!undoStep(context.doc, notes, &step)) return withoutChange(makeError("nothing_to_do", "There is nothing to undo."));
        return answer(okText(context.doc, "undid " + labelOf(context.doc, step)), {{"undone", true}, {"label", labelOf(context.doc, step)}});
    }
    auto positions = latestEdits(context.doc, notes, context.actor, count);
    if (positions.empty())
        return withoutChange(makeError("nothing_to_do", "You have made no edit that could be undone.", "Action \"undo\" only takes back your own work. To take back something of the user or of another AI, because the user asked for it, use action \"revert\" with its id."));
    return takeBackAndTell(context, state, std::move(positions), {});
}

CommandResult redoOwn(CommandContext& context, AppState& state, HistoryNotes& notes) {
    Document& d = context.doc;
    const bool user = context.actor.kind == Actor::Kind::user;
    if (user || (d.canRedo() && d.history()[d.historyPosition()].actor == context.actor)) {
        HistoryStep step;
        const ProjectPtr before = d.snapshot();
        if (!redoStep(d, notes, &step)) return withoutChange(makeError("nothing_to_do", "There is nothing to redo."));
        touchProposal(context);
        return answer(okText(d, "did " + labelOf(d, step) + " again: " + changeText(*before, d.project())), {{"label", labelOf(d, step)}});
    }
    // An undo between edits of others is an edit itself: taking that back is the redo.
    const auto live = liveEntries(d, notes);
    for (std::size_t i = d.historyPosition(); i-- > 0;)
        if (live[i] && d.history()[i].actor == context.actor) {
            if (notes.reverts.count(d.history()[i].id) == 0) break;
            return takeBackAndTell(context, state, {i}, d.history()[i].label);
        }
    return withoutChange(makeError("nothing_to_do", "There is no undone edit of yours that could be done again.", "After a new edit, undone ones are gone."));
}

CommandResult history(AppState& state, CommandContext& context, const Args& args) {
    Document& d = context.doc;
    HistoryNotes& notes = state.notes(context);
    const std::string action = args.text("action"), id = args.text("id"), name = trimmed(args.text("name"));
    const int count = args.integer("count", action == "list" ? 15 : 1);
    if (action == "list") return list(d, notes, context.actor, count);
    if (action == "revert" || (action == "undo" && !id.empty())) {
        if (id.empty()) return withoutChange(makeError("invalid_params", "Say which edit to revert with \"id\", e.g. \"h12\", or a whole turn, \"u3\".", "Action \"list\" shows them."));
        auto positions = findEntries(d, notes, id);
        if (!positions) return withoutChange(positions.error());
        return takeBackAndTell(context, state, std::move(*positions), id[0] == 'u' ? "turn " + id : std::string());
    }
    if (action == "undo") return undoOwn(context, state, notes, count);
    if (action == "redo") return redoOwn(context, state, notes);

    if (action == "checkpoint") {
        static constexpr std::size_t kMost = 30;
        if (notes.checkpoints.size() >= kMost) notes.checkpoints.erase(notes.checkpoints.begin());
        const std::string label = name.empty() ? "checkpoint " + std::to_string(notes.checkpoints.size() + 1) : name;
        notes.checkpoints.push_back({label, nowSeconds(), newestEntry(d), d.snapshot()});
        return answer("Checkpoint \"" + label + "\" is set. Action \"restore\" with this name goes back to it.", {{"name", label}});
    }
    if (action == "restore") {
        std::vector<std::string> known;
        for (const auto& c : notes.checkpoints) known.push_back("\"" + c.name + "\"");
        const Checkpoint* c = notes.checkpoint(name.empty() && !notes.checkpoints.empty() ? notes.checkpoints.back().name : name);
        if (!c) return withoutChange(makeError("not_found", known.empty() ? "There is no checkpoint yet." : "There is no checkpoint \"" + name + "\".", known.empty() ? "Set one with action \"checkpoint\" before you try something." : "There are " + joined(known) + "."));
        auto back = restoreCheckpoint(d, *c, {"Back to \"" + c->name + "\"", context.actor});
        if (!back) return withoutChange(back.error());
        touchProposal(context);
        CommandOutput out(Json{{"name", c->name}});
        out.text = okText(d, "back to \"" + c->name + "\": " + changeText(*back->before, *back->after) + (context.actor.isAi() ? ". What others changed since then was kept" : ""));
        out.warnings = back->kept;
        return out;
    }
    if (action == "begin") {
        if (Turn* open = notes.openTurn(context.actor)) closeTurn(notes, *open, newestEntry(d));
        const Turn turn{"u" + std::to_string(notes.nextTurn++), name.empty() ? "AI edits" : name, context.actor, newestEntry(d), 0, true, nowSeconds()};
        notes.turns.push_back(turn);
        return answer("Turn " + turn.id + " \"" + turn.label + "\" has begun: all your edits are one undo step for the user until action \"end\".", {{"turn", turn.id}});
    }
    // "end"
    Turn* open = notes.openTurn(context.actor);
    if (!open) return makeError("nothing_to_do", "You have no open turn.", "Start one with action \"begin\".");
    const Turn turn = *open;
    const auto edits = std::count_if(d.history().begin(), d.history().begin() + static_cast<std::ptrdiff_t>(d.historyPosition()), [&](const HistoryEntry& e) { return turn.contains(e); });
    closeTurn(notes, *open, newestEntry(d));
    if (edits == 0) return answer("Turn " + turn.id + " has ended without an edit.", {{"turn", turn.id}, {"edits", 0}});
    return answer("Turn " + turn.id + " \"" + turn.label + "\" has ended: " + counted(edits, "edit") + ", one undo step. Action \"revert\" with id \"" + turn.id + "\" takes it back later.", {{"turn", turn.id}, {"edits", edits}});
}

}  // namespace

void touchProposal(CommandContext& context) {
    if (Proposal* p = AppState::proposalOf(context)) context.session.proposals().touched(*p);
}

CommandResult takeBackAndTell(CommandContext& context, AppState& state, std::vector<std::size_t> positions, const std::string& what) {
    Document& d = context.doc;
    HistoryNotes& notes = state.notes(context);
    std::string names;
    for (const std::size_t i : positions) {
        const auto& e = d.history()[i];
        names += (names.empty() ? "" : ", ") + entryName(e) + " \"" + e.label + "\"";
    }
    if (!what.empty()) names = what;
    const std::string label = positions.size() == 1 ? "Undo " + d.history()[positions.front()].label : "Undo " + std::to_string(positions.size()) + " edits";
    auto back = takeBack(d, notes, std::move(positions), {label, context.actor});
    if (!back) return withoutChange(back.error());
    touchProposal(context);
    CommandOutput out(Json{{"undone", true}, {"label", label}});
    out.text = okText(d, "took back " + names + ": " + changeText(*back->before, *back->after) + (back->plainUndo ? "" : ". Later edits stay"));
    for (const auto& k : back->kept) out.warnings.push_back("kept, because it was changed again later: " + k);
    return out;
}

void addHistoryCommands(CommandRegistry& registry, const StatePtr& state) {
    Command h;
    h.name = "history";
    h.title = "History";
    h.titleZh = "历史";
    h.description =
        "Undo, redo and the list of who changed what. Actions: \"list\" shows edits (h12), turns (u3) and checkpoints. \"undo\" takes back your own last edit, or `count` of them, never the user's. "
        "\"revert\" takes back one earlier edit or turn by `id` and keeps everything that came later; revert the user's edits only when asked. \"redo\". "
        "\"begin\" with `name` groups your next edits into one undo step until \"end\": use it whenever a request takes several edits. "
        "\"checkpoint\" with `name` remembers the song, \"restore\" goes back to it and keeps what others changed.";
    h.kind = CommandKind::control;
    h.params = {optional("action", schema::withDefault(schema::oneOf({"list", "undo", "redo", "revert", "begin", "end", "checkpoint", "restore"}, "What to do"), "list")),
                optional("id", schema::text("Edit or turn for revert and undo: \"h12\", \"u3\"")),
                optional("name", schema::text("What a turn is about (\"busier bass\"), or the name of a checkpoint")),
                optional("count", schema::integer("Edits to undo or to list", 1, 200))};
    h.run = [state](CommandContext& context, const Args& args) {
        const AppState::Acting acting(*state, context.actor.name);
        return history(*state, context, args);
    };
    registry.add(std::move(h));

    // What the buttons and shortcuts do: whole steps, whoever made them, and no error when there is nothing left.
    const auto addStep = [&](const char* name, const char* title, const char* titleZh, const char* description, bool (*step)(Document&, const HistoryNotes&, HistoryStep*)) {
        Command c;
        c.name = name;
        c.title = title;
        c.titleZh = titleZh;
        c.description = description;
        c.kind = CommandKind::control;
        c.advanced = c.palette = true;
        c.run = [state, step](CommandContext& context, const Args&) -> CommandResult {
            HistoryStep done;
            if (!step(context.doc, state->notes(context), &done)) return answer("There is nothing left.", {{"done", false}});
            const auto& entry = context.doc.history()[done.first];
            const std::string label = labelOf(context.doc, done);
            touchProposal(context);
            return answer(okText(context.doc, label + " by " + whoText(entry.actor, context.actor)), {{"done", true}, {"label", label}, {"by", entry.actor.isAi() ? entry.actor.name : std::string()}});
        };
        registry.add(std::move(c));
    };
    addStep("edit_undo", "Undo", "撤销", "Takes back the last step in the song, whoever made it; everything an AI did in one turn is one step. AIs use \"history\" instead, which never touches the user's work.", undoStep);
    addStep("edit_redo", "Redo", "重做", "Brings back the step that was undone last.", redoStep);
}

}  // namespace bitlody::server
