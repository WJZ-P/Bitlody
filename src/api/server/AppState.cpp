#include "api/server/AppState.h"

#include "api/server/Commands.h"
#include "api/server/Text.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <utility>

namespace bitlody::server {

AppState* AppState::of(Session& session) {
    // The state is part of the "proposal" command, so there is no global that could outlive a session.
    const Command* c = session.commands().find("proposal");
    const auto* holder = c && c->run ? c->run.target<ProposalCommand>() : nullptr;
    return holder ? holder->state.get() : nullptr;
}

void AppState::attach(Session& session) {
    if (session_ == &session) return;
    session_ = &session;
    connections_.clear();
    connections_.push_back(session.document().changed.connect([this](const DocumentChange& c) { songChanged(c); }));
    connections_.push_back(session.proposals().changed.connect([this](const Proposal& p) { proposalChanged(p); }));
}

Proposal* AppState::proposalOf(CommandContext& context) {
    if (!context.isProposal()) return nullptr;
    for (const auto& p : context.session.proposals().all())
        if (p->doc.get() == &context.doc) return p.get();
    return nullptr;
}

HistoryNotes& AppState::notes(CommandContext& context) {
    attach(context.session);
    const Proposal* p = proposalOf(context);
    return notes_[p ? p->id : std::string()];
}

void AppState::tellAll(const Notice& notice) {
    for (auto& [name, ai] : ais_)
        if (ai.known && name != acting_) ai.notices.push_back(notice);
}

void AppState::songChanged(const DocumentChange& change) {
    if (change.kind == DocumentChange::Kind::load) {
        // Everything refers to the old song. Its ids may exist in the new one, where they mean something else.
        notes_.clear();
        for (auto& [name, ai] : ais_) {
            ai.proposal.clear();
            ai.notices.clear();
            ai.seenEntry = 0;
        }
        tellAll({"Another song has been opened since your last call. Read it before you change it: ids and names are different now.", true});
        return;
    }
    // A command that fails takes its changes back and reports "undo" too, but then no entry of the history moved.
    const auto& history = session_->document().history();
    const std::size_t next = session_->document().historyPosition();
    const bool undone = change.kind == DocumentChange::Kind::undo && next < history.size() && history[next].label == change.label && history[next].actor == change.actor;
    const bool redone = change.kind == DocumentChange::Kind::redo;
    if ((undone || redone) && change.actor.isAi() && change.actor.name != acting_)
        if (const auto it = ais_.find(change.actor.name); it != ais_.end())
            it->second.notices.push_back({std::string("The user ") + (undone ? "undid" : "brought back") + " your edit \"" + change.label + "\".", false});
}

void AppState::proposalChanged(const Proposal& p) {
    const bool accepted = p.state == Proposal::State::accepted;
    if ((!accepted && p.state != Proposal::State::rejected) || !decided_.insert(p.id).second) return;
    const auto it = ais_.find(p.author.name);
    if (it == ais_.end()) return;
    AiState& ai = it->second;
    const bool wasOpen = ai.proposal == p.id;
    if (wasOpen) ai.proposal.clear();
    if (p.author.name == acting_) return;
    std::string text = std::string("The user has ") + (accepted ? "accepted" : "rejected") + " your proposal " + p.id + " \"" + p.title + "\"";
    if (wasOpen) text += " while you were working on it. Your edits change the song itself from now on";
    ai.notices.push_back({text + ".", wasOpen});
}

void AppState::keepResult(std::uint64_t activity, CommandResult result) {
    const auto it = calls.find(activity);
    if (it == calls.end() || it->second.delivered) return;
    it->second.result = std::move(result);
    it->second.finishedAt = nowSeconds();
    // Pictures and long lists add up when nobody fetches them.
    static constexpr double kKeepSeconds = 900.0;
    static constexpr int kMost = 10;
    int kept = 0;
    for (auto c = calls.end(); c != calls.begin();) {       // from the newest
        --c;
        if (!c->second.result || (++kept <= kMost && nowSeconds() - c->second.finishedAt < kKeepSeconds)) continue;
        c = calls.erase(c);
    }
}

namespace {

// What others did to the song since the last call of this AI: "the user: Move clip, Volume x2".
std::string changesByOthers(const Document& song, const Actor& me, std::uint64_t since) {
    struct Item { std::string who, what; int times; };
    std::vector<Item> items;
    int more = 0;
    for (std::size_t i = 0; i < song.historyPosition(); ++i) {
        const auto& e = song.history()[i];
        if (e.id <= since || e.actor == me) continue;
        const std::string who = e.actor.isAi() ? e.actor.name : e.actor.kind == Actor::Kind::user ? "the user" : "Bitlody";
        const auto same = std::find_if(items.begin(), items.end(), [&](const Item& item) { return item.who == who && item.what == e.label; });
        if (same != items.end()) ++same->times;
        else if (items.size() < 5) items.push_back({who, e.label, 1});
        else ++more;
    }
    std::string text, who;
    for (const auto& item : items) {
        text += item.who == who ? ", " : (text.empty() ? "" : "; ") + item.who + ": ";
        text += item.what + (item.times > 1 ? " x" + std::to_string(item.times) : "");
        who = item.who;
    }
    if (more > 0) text += " and " + std::to_string(more) + " more";
    return text;
}

// Some clients write lists and objects as text: "ops": "[{...}]". What is meant is clear, so take it.
void unpackTexts(const Command& command, Json& params) {
    if (!params.is_object()) return;
    for (const auto& p : command.params) {
        const std::string type = textOf(p.schema, "type");
        const auto it = params.find(p.name);
        if (it == params.end() || !it->is_string() || (type != "array" && type != "object")) continue;
        const std::string& text = it->get_ref<const std::string&>();
        if (nestingDepth(text) > kDeepestJson) continue;
        Json inner = Json::parse(text, nullptr, false);
        if (type == "array" ? inner.is_array() : inner.is_object()) *it = std::move(inner);
    }
}

}  // namespace
}  // namespace bitlody::server

namespace bitlody {

namespace {

constexpr int kLookAgain = 20, kLongestDrag = 30'000;       // milliseconds

// Everything between the beginning and the end of a drag belongs to one step of the user. What an AI changed in the
// meantime would become part of it, and be lost when the user takes the drag back.
bool waitsForHand(const Command& command) {
    if (command.kind == CommandKind::edit || command.kind == CommandKind::file) return true;
    for (const char* name : {"history", "edit_undo", "edit_redo", "proposal_accept"})
        if (command.name == name) return true;
    return false;
}

void runWhenFree(Session& session, const Actor& actor, const std::string& wanted, Json params, CommandDone done, int waited) {
    using namespace server;
    std::string name = wanted;
    const Command* command = session.commands().find(name);
    if (command) unpackTexts(*command, params);
    // A single command inside command_run is run as itself, so that the activity list and the history show
    // what really happens.
    if (name == "command_run" && memberOf(params, "commands").is_null())
        if (const std::string inner = textOf(params, "command"); !inner.empty()) {
            name = inner;
            command = session.commands().find(name);
            Json own = memberOf(params, "params");
            params = std::move(own);
            if (command) unpackTexts(*command, params);
        }

    AppState* state = AppState::of(session);
    if (!state) {
        session.runAs(actor, {}, name, std::move(params), std::move(done));
        return;
    }
    state->attach(session);
    AiState& ai = state->ai(actor.name);
    const Document& song = session.document();
    if (command && song.inGroup() && ai.proposal.empty() && waitsForHand(*command)) {
        if (waited >= kLongestDrag) {
            done(makeError("busy", "The user is in the middle of a change. Nothing was changed.", "Try again in a moment."));
            return;
        }
        juce::Timer::callAfterDelay(kLookAgain, [&session, alive = state->weak_from_this(), control = bitlody::detail::currentCallSlot, actor, name, params = std::move(params), done = std::move(done), waited] {
            if (alive.expired()) return;                    // closed; whoever asked has been told
            if (control && control->cancelled) {
                done(makeError("cancelled", "Stopped on request. Nothing was changed."));
                return;
            }
            const CurrentCallScope scope(control);
            runWhenFree(session, actor, name, params, done, waited + kLookAgain);
        });
        return;
    }
    const auto newestEntry = [&song] { return song.history().empty() ? 0 : song.history().back().id; };
    if (ai.known)
        if (const auto changes = changesByOthers(song, actor, ai.seenEntry); !changes.empty()) ai.notices.push_back({"The song has changed since your last call. " + changes + ".", false});
    ai.known = true;
    ai.seenEntry = std::max(ai.seenEntry, newestEntry());

    if (command && command->kind == CommandKind::edit) {
        const auto stop = std::find_if(ai.notices.begin(), ai.notices.end(), [](const Notice& n) { return n.stopsEdit; });
        if (stop != ai.notices.end()) {
            Error e = makeError("interrupted", stop->text + " Nothing was changed.", "If this edit is still wanted, send it again.");
            ai.notices.erase(stop);
            done(std::move(e));
            return;
        }
    }
    std::vector<std::string> news;
    for (auto& n : ai.notices) news.push_back(std::move(n.text));
    ai.notices.clear();

    // A turn that was never closed ends by itself, or it would swallow what the AI does an hour later.
    static constexpr double kTurnPause = 600.0;
    CommandContext songContext{session, session.document(), actor};
    if (Turn* turn = state->notes(songContext).openTurn(actor)) {
        if (nowSeconds() - turn->lastUsed > kTurnPause) {
            turn->open = false;
            turn->until = newestEntry();
        }
        turn->lastUsed = nowSeconds();
    }

    const std::string proposal = ai.proposal;
    const auto control = bitlody::detail::currentCallSlot ? bitlody::detail::currentCallSlot : std::make_shared<CallControl>();
    // runAs() makes the entry in the activity log; the first one that appears is this call.
    const Connection watch = session.activity().changed.connect([&, control](const Activity& a) {
        if (control->activity != 0 || !a.running) return;
        control->activity = a.id;
        state->calls[a.id] = RunningCall{control, actor.name, name, {}, false, {}, 0.0};
    });
    const CurrentCallScope scope(control);
    const AppState::Acting acting(*state, actor.name);
    session.runAs(actor, proposal, name, std::move(params), [&session, control, news = std::move(news), actor, done = std::move(done)](CommandResult result) {
        AppState* state = AppState::of(session);
        if (result) {
            for (const auto& n : news) result->warnings.push_back(n);
        } else if (!news.empty()) {
            Error e = result.error();
            e.hint += (e.hint.empty() ? "" : " ") + joined(news, " ");
            result = std::move(e);
        }
        const Document& song = session.document();
        AiState& ai = state->ai(actor.name);
        if (!song.history().empty() && song.history().back().actor == actor) ai.seenEntry = std::max(ai.seenEntry, song.history().back().id);

        const std::uint64_t id = control->activity;
        std::vector<std::function<void(const CommandResult&)>> waiting;
        if (const auto it = state->calls.find(id); it != state->calls.end()) {
            waiting.swap(it->second.waiting);
            it->second.delivered = !waiting.empty();
        }
        for (const auto& w : waiting) w(result);
        done(std::move(result));        // may call keepResult()
        if (const auto it = state->calls.find(id); it != state->calls.end() && !it->second.result) state->calls.erase(it);
    });
}

}  // namespace

void runForAi(Session& session, const Actor& actor, const std::string& command, Json params, CommandDone done) { runWhenFree(session, actor, command, std::move(params), std::move(done), 0); }

double activityProgress(Session& session, std::uint64_t activity) {
    server::AppState* state = server::AppState::of(session);
    if (!state) return -1.0;
    const auto it = state->calls.find(activity);
    return it == state->calls.end() || it->second.result ? -1.0 : static_cast<double>(it->second.control->fraction.load());
}

}  // namespace bitlody
