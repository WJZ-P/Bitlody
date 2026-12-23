#include "api/server/AppState.h"
#include "api/server/Commands.h"
#include "api/server/Text.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <memory>
#include <utility>

namespace bitlody::server {

namespace {

constexpr int kLongestWait = 40;            // seconds; AI clients give up on a call after about a minute

const Activity* findActivity(Session& session, std::uint64_t id) {
    const auto& items = session.activity().items();
    const auto it = std::find_if(items.begin(), items.end(), [&](const Activity& a) { return a.id == id; });
    return it == items.end() ? nullptr : &*it;
}

std::string progressText(double fraction) { return fraction < 0.0 ? "" : ", " + std::to_string(static_cast<int>(fraction * 100.0 + 0.5)) + "%"; }

CommandResult list(CommandContext& context, const Args& args) {
    const std::string client = args.text("client");
    const int limit = args.integer("limit");
    std::string text;
    Json items = Json::array();
    const auto& all = context.session.activity().items();
    for (auto it = all.rbegin(); it != all.rend() && static_cast<int>(items.size()) < limit; ++it) {
        const Activity& a = *it;
        if (!client.empty() && a.client != client) continue;
        const double progress = a.running ? activityProgress(context.session, a.id) : -1.0;
        text += std::to_string(a.id) + " " + clockTime(a.time) + " " + a.client + ": " + a.title + (a.running ? " (running" + progressText(progress) + ")" : !a.ok ? " (failed: " + a.error + ")" : a.summary.empty() ? "" : " | " + a.summary) + "\n";
        items.push_back({{"id", a.id}, {"client", a.client}, {"command", a.command}, {"title", a.title}, {"summary", a.summary}, {"time", a.time}, {"durationMs", roundTo(a.durationMs, 1)}, {"running", a.running}, {"ok", a.ok}, {"error", a.error},
                         {"history", a.historyEntry == 0 ? Json() : Json("h" + std::to_string(a.historyEntry))}, {"progress", progress < 0.0 ? Json() : Json(roundTo(progress, 3))}});
    }
    return answer(text.empty() ? "No AI has done anything yet." : trimmed(text), {{"activities", std::move(items)}});
}

// History positions of the edits behind activities, without those that are gone already.
CommandResult revert(AppState& state, CommandContext& context, const Args& args) {
    Document& song = context.session.document();
    CommandContext songContext{context.session, song, context.actor};       // activities with an edit are always about the song itself
    const HistoryNotes& notes = state.notes(songContext);
    const auto live = liveEntries(song, notes);
    std::vector<std::size_t> positions;
    std::string what;
    if (args.has("client")) {
        const Actor client = Actor::ai(args.text("client"));
        for (const auto& step : historySteps(song, notes)) {
            std::vector<std::size_t> found;
            for (std::size_t i = step.first; i < step.first + step.count && i < song.historyPosition(); ++i)
                if (live[i] && song.history()[i].actor == client && notes.reverts.count(song.history()[i].id) == 0) found.push_back(i);
            if (found.empty()) continue;
            positions = std::move(found);
            what = "\"" + labelOf(song, step) + "\" by " + client.name;
        }
        if (positions.empty()) return makeError("nothing_to_do", client.name + " has no edit in the song that could be taken back.");
    } else {
        if (!args.has("id")) return makeError("invalid_params", "Say which activity to take back with \"id\", or give a \"client\" to take back what it did last.", "activity_list shows the ids.");
        const auto id = static_cast<std::uint64_t>(std::max(0, args.integer("id")));
        const Activity* a = findActivity(context.session, id);
        if (!a) return makeError("not_found", "There is no activity " + std::to_string(id) + ".", "activity_list shows the ids.");
        if (a->historyEntry == 0) return makeError("nothing_to_do", "\"" + a->title + "\" has not changed the song.");
        const auto& history = song.history();
        const auto it = std::find_if(history.begin(), history.end(), [&](const HistoryEntry& e) { return e.id == a->historyEntry; });
        const auto position = static_cast<std::size_t>(it - history.begin());
        if (it == history.end() || position >= song.historyPosition() || !live[position]) return makeError("nothing_to_do", "\"" + a->title + "\" has been taken back already.");
        positions = {position};
    }
    return takeBackAndTell(songContext, state, std::move(positions), what);
}

void result(const StatePtr& state, CommandContext& context, const Args& args, const CommandDone& done) {
    const auto id = static_cast<std::uint64_t>(std::max(0, args.integer("id")));
    const auto it = state->calls.find(id);
    if (it == state->calls.end()) {
        const Activity* a = findActivity(context.session, id);
        if (!a) done(makeError("not_found", "There is no activity " + std::to_string(id) + ".", "activity_list shows what has run."));
        else if (!a->ok) done(makeError("failed", a->title + " has failed: " + a->error));
        else done(answer(a->title + " is finished" + (a->summary.empty() ? "" : ": " + a->summary) + ". Its full answer is no longer kept.", {{"running", a->running}}));
        return;
    }
    if (it->second.result) {
        CommandResult kept = std::move(*it->second.result);
        state->calls.erase(it);
        done(std::move(kept));
        return;
    }
    // Whichever comes first: the result, or the end of the patience.
    const auto answered = std::make_shared<bool>(false);
    it->second.waiting.push_back([answered, done](const CommandResult& r) {
        if (!std::exchange(*answered, true)) done(r);
    });
    const std::weak_ptr<AppState> weak = state;
    juce::Timer::callAfterDelay(args.integer("wait") * 1000 + 1, [weak, answered, done, id] {
        const auto alive = weak.lock();     // the app may have closed in the meantime
        if (!alive || std::exchange(*answered, true)) return;
        const auto call = alive->calls.find(id);
        const double fraction = call == alive->calls.end() ? -1.0 : static_cast<double>(call->second.control->fraction.load());
        done(answer("Still running" + progressText(fraction) + ". Nothing has failed. Ask again with activity_result.", {{"running", true}, {"progress", fraction < 0.0 ? Json() : Json(roundTo(fraction, 3))}}));
    });
}

CommandResult cancel(AppState& state, CommandContext& context, const Args& args) {
    const auto id = static_cast<std::uint64_t>(std::max(0, args.integer("id")));
    const auto it = state.calls.find(id);
    if (it == state.calls.end() || it->second.result) return makeError("nothing_to_do", "Activity " + std::to_string(id) + " is not running.");
    it->second.control->cancelled = true;
    const Activity* a = findActivity(context.session, id);
    return answer("Asked \"" + (a ? a->title : it->second.command) + "\" to stop.");
}

}  // namespace

void addActivityCommands(CommandRegistry& registry, const StatePtr& state) {
    const auto id = [](const char* text) { return schema::integer(text, 1, 2000000000); };

    Command l;
    l.name = "activity_list";
    l.title = "AI activity";
    l.titleZh = "AI 活动";
    l.description = "Lists what AIs have run lately, newest first: who, what, the effect on the song, and whether it still runs.";
    l.advanced = true;
    l.params = {optional("limit", schema::withDefault(schema::integer("How many", 1, 500), 20)), optional("client", schema::text("Only this one, e.g. \"Claude Code\""))};
    l.run = list;
    registry.add(std::move(l));

    Command r;
    r.name = "activity_revert";
    r.title = "Take back AI edit";
    r.titleZh = "撤销 AI 的修改";
    r.description = "Takes back what an activity did to the song and keeps everything that came later. With `client` instead of `id`: the last step of that AI, which is everything it did in one turn.";
    r.kind = CommandKind::control;
    r.advanced = true;
    r.params = {optional("id", id("Activity")), optional("client", schema::text("Name of an AI, e.g. \"Claude Code\""))};
    r.run = [state](CommandContext& context, const Args& args) {
        const AppState::Acting acting(*state, context.actor.name);
        return revert(*state, context, args);
    };
    registry.add(std::move(r));

    Command w;
    w.name = "activity_result";
    w.title = "Get result";
    w.titleZh = "取回结果";
    w.description = "Waits for a command that took longer than a call may last, and returns its answer. The first answer told you the id.";
    w.advanced = true;
    w.params = {required("id", id("Activity")), optional("wait", schema::withDefault(schema::integer("Longest wait in seconds", 0, kLongestWait), 30))};
    w.runAsync = [state](CommandContext& context, const Args& args, const CommandDone& done) { result(state, context, args, done); };
    registry.add(std::move(w));

    Command c;
    c.name = "activity_cancel";
    c.title = "Stop activity";
    c.titleZh = "停止活动";
    c.description = "Stops a running command such as an export.";
    c.kind = CommandKind::control;
    c.advanced = true;
    c.params = {required("id", id("Activity"))};
    c.run = [state](CommandContext& context, const Args& args) { return cancel(*state, context, args); };
    registry.add(std::move(c));
}

}  // namespace bitlody::server
