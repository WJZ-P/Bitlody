#include "api/server/AppState.h"
#include "api/server/Commands.h"
#include "api/server/Text.h"
#include "core/Diff.h"

namespace bitlody::server {

namespace {

const char* toString(Proposal::State s) {
    switch (s) {
        case Proposal::State::drafting: return "drafting";
        case Proposal::State::ready: return "ready";
        case Proposal::State::accepted: return "accepted";
        case Proposal::State::rejected: return "rejected";
    }
    return "drafting";
}

std::string changesOf(const Proposal& p) {
    const auto after = p.doc->snapshot();
    const auto text = diffProjects(*p.base, *after).summary(*p.base, *after);
    return text.empty() ? "no changes yet" : text;
}

std::string titleOf(const Proposal& p) { return p.id + " \"" + p.title + "\""; }

Json dataOf(const Proposal& p) {
    return {{"id", p.id}, {"title", p.title}, {"note", p.note}, {"state", toString(p.state)}, {"by", p.author.name}, {"time", p.time}, {"changes", changesOf(p)}};
}

// The proposal a command means when it does not say which.
Result<Proposal*> chosen(CommandContext& context, const Args& args) {
    ProposalStore& store = context.session.proposals();
    if (const auto id = args.text("id"); !id.empty()) {
        if (Proposal* p = store.find(id)) return p;
        return makeError("not_found", "There is no proposal \"" + id + "\".", store.all().empty() ? "There are none at the moment." : "proposal with action \"status\" lists them.");
    }
    if (Proposal* p = store.pending()) return p;
    return makeError("not_found", "No proposal is waiting for a decision.");
}

CommandResult status(CommandContext& context, const AiState& ai) {
    std::string text;
    Json items = Json::array();
    const auto& all = context.session.proposals().all();
    for (auto it = all.rbegin(); it != all.rend() && items.size() < 10; ++it) {
        const Proposal& p = **it;
        const bool mine = p.author == context.actor;
        text += titleOf(p) + (mine ? "" : " by " + p.author.name) + ": " + toString(p.state)
                + (p.id == ai.proposal ? ", your edits go here" : p.state == Proposal::State::ready ? ", waits for the user" : "") + " | " + changesOf(p) + "\n";
        items.push_back(dataOf(p));
    }
    if (text.empty()) text = "There are no proposals. Your edits change the song directly.\n";
    text.pop_back();
    return answer(std::move(text), {{"proposals", std::move(items)}, {"open", ai.proposal.empty() ? Json() : Json(ai.proposal)}});
}

}  // namespace

CommandResult ProposalCommand::operator()(CommandContext& context, const Args& args) const {
    ProposalStore& store = context.session.proposals();
    state->attach(context.session);
    AiState& ai = state->ai(context.actor.name);
    const AppState::Acting acting(*state, context.actor.name);
    const std::string action = args.text("action"), title = trimmed(args.text("title"));
    if (action == "status") return status(context, ai);
    if (!context.actor.isAi()) return makeError("not_allowed", "Only AIs make proposals.", "proposal_accept and proposal_reject decide about them.");

    if (action == "begin") {
        if (Proposal* open = store.find(ai.proposal)) return makeError("already_open", "You are still working on proposal " + titleOf(*open) + ".", "Finish it with action \"submit\" or drop it with \"withdraw\".");
        if (title.empty()) return makeError("invalid_params", "A proposal needs a \"title\" that tells the user what it is about, e.g. \"Busier bass in the chorus\".");
        Proposal& p = store.begin(title, context.actor);
        p.note = args.text("note");
        ai.proposal = p.id;
        store.touched(p);
        return answer("Proposal " + titleOf(p) + " is open. All your edits go there from now on, and the user sees them as a preview; the song itself does not change until the user accepts. Action \"submit\" when it is ready.", dataOf(p));
    }

    // The others work on the open one, or on one of the caller by its id.
    const std::string id = args.text("id", ai.proposal);
    Proposal* p = store.find(id);
    if (!p) return makeError("not_found", id.empty() ? "You have no open proposal." : "There is no proposal \"" + id + "\".", "Start one with action \"begin\".");
    if (!(p->author == context.actor)) return makeError("not_allowed", "Proposal " + titleOf(*p) + " belongs to " + p->author.name + ".");
    if (p->state == Proposal::State::accepted || p->state == Proposal::State::rejected) return makeError("already_decided", "Proposal " + titleOf(*p) + " is already " + toString(p->state) + ".", "Start a new one with action \"begin\".");
    if (!title.empty()) p->title = title;
    if (args.has("note")) p->note = args.text("note");

    if (action == "submit") {
        const auto after = p->doc->snapshot();
        if (diffProjects(*p->base, *after).empty()) return makeError("nothing_to_do", "Proposal " + titleOf(*p) + " has no changes yet.", "Make your edits first, or drop it with action \"withdraw\".");
        p->state = Proposal::State::ready;
        if (ai.proposal == p->id) ai.proposal.clear();
        store.touched(*p);
        return answer("Proposal " + titleOf(*p) + " is waiting for the user: " + changesOf(*p) + ". Tell the user what it does and why. Your next edits change the song itself; action \"reopen\" lets you go on with the proposal.", dataOf(*p));
    }
    if (action == "reopen") {
        if (Proposal* open = store.find(ai.proposal); open && open != p) return makeError("already_open", "You are working on proposal " + titleOf(*open) + ".", "Submit or withdraw it first.");
        p->state = Proposal::State::drafting;
        ai.proposal = p->id;
        store.touched(*p);
        return answer("Proposal " + titleOf(*p) + " is open again: your edits go there.", dataOf(*p));
    }
    // "withdraw"
    if (ai.proposal == p->id) ai.proposal.clear();
    if (auto r = store.reject(p->id); !r) return r.error();
    return answer("Proposal " + titleOf(*p) + " is withdrawn. The song has not changed.", dataOf(*p));
}

void addProposalCommands(CommandRegistry& registry, const StatePtr& state) {
    Command c;
    c.name = "proposal";
    c.title = "Proposal";
    c.titleZh = "提案";
    c.description =
        "Prepare changes without touching the song: the user sees and hears a preview and accepts or rejects it. Use it for big or risky changes, for alternatives, and when the user asks for suggestions. "
        "\"begin\" with a `title`: from then on all your edits go to the proposal and you read the song as it would be. \"submit\" hands it to the user. "
        "\"status\" shows what became of your proposals, \"withdraw\" drops one, \"reopen\" goes on with one after feedback.";
    c.kind = CommandKind::control;
    c.params = {optional("action", schema::withDefault(schema::oneOf({"begin", "submit", "status", "withdraw", "reopen"}, "What to do"), "status")),
                optional("title", schema::text("What it is about, for the user: \"Busier bass in the chorus\"")),
                optional("note", schema::text("Why, in one or two sentences, for the user")),
                optional("id", schema::text("\"p2\"; default: the one you are working on"))};
    c.run = ProposalCommand{state};
    registry.add(std::move(c));

    const auto addDecision = [&](const char* name, const char* title, const char* titleZh, const char* description, bool accept) {
        Command d;
        d.name = name;
        d.title = title;
        d.titleZh = titleZh;
        d.description = description;
        d.kind = CommandKind::control;
        d.advanced = d.palette = true;
        d.params = {optional("id", schema::text("\"p2\"; default: the newest one that waits"))};
        d.run = [state, accept](CommandContext& context, const Args& args) -> CommandResult {
            auto p = chosen(context, args);
            if (!p) return p.error();
            state->attach(context.session);
            const AppState::Acting acting(*state, context.actor.name);
            ProposalStore& store = context.session.proposals();
            if (auto r = accept ? store.accept((*p)->id) : store.reject((*p)->id); !r) return r.error();
            return answer(accept ? okText(context.session.document(), "accepted " + titleOf(**p) + ": " + changesOf(**p)) : "Proposal " + titleOf(**p) + " is rejected. The song has not changed.", dataOf(**p));
        };
        registry.add(std::move(d));
    };
    addDecision("proposal_accept", "Accept proposal", "接受提案", "Puts a proposal into the song as one undo step and keeps what the user changed in the meantime. This is the user's decision: an AI runs it only after the user has said yes.", true);
    addDecision("proposal_reject", "Reject proposal", "拒绝提案", "Drops a proposal. The song stays as it is.", false);
}

}  // namespace bitlody::server
