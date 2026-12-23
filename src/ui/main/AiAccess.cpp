#include "ui/main/AiAccess.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace bitlody::ui {

namespace {

// Commands beside the queries that leave nothing behind: they play, point, select and look. Everything else is refused,
// so that a new command is never open by accident. "ui_input" is missing on purpose: with a mouse an AI could accept
// its own proposal or change this very setting.
constexpr std::array<std::string_view, 20> kHarmless = {"activity_cancel", "edit_copy", "edit_select_all", "note_select_all", "loop_set", "loop_toggle", "metronome_toggle", "panic", "plugin_window", "render_preview", "track_view",
                                                        "transport_play", "transport_seek", "transport_stop", "transport_toggle", "transport_toggle_return", "ui_reveal", "ui_select", "ui_show", "ui_toast"};

bool isAlwaysHarmless(const Command& c) { return c.kind == CommandKind::query || std::find(kHarmless.begin(), kHarmless.end(), c.name) != kHarmless.end(); }

// Some commands do many things; what they do now is in the action.
bool isHarmless(const Command& c, const Args& args) {
    const std::string action = args.text("action");
    if (c.name == "history") return action.empty() || action == "list";
    if (c.name == "transport") return action != "record";
    if (c.name == "proposal") return action.empty() || action == "status";
    return isAlwaysHarmless(c);
}

// What works on the proposal and not on the song when one is open.
bool staysInProposal(const Command& c) { return c.kind == CommandKind::edit || c.name == "history" || c.name == "edit_undo" || c.name == "edit_redo"; }

}  // namespace

std::optional<Error> AiAccess::refusal(const Command& c, const CommandContext& context, const Args& args) {
    if (!context.actor.isAi() || isHarmless(c, args)) return std::nullopt;
    const auto access = context.session.settings().get<std::string>("ai.access", "full");
    if (access == "read")
        return makeError("not_allowed", "The user has set AIs to \"look only\": you can read, play and analyse the song, but not change anything.", "Tell the user what you would do. The user can allow changes under Settings > AI.");
    if (access != "propose" || c.name == "proposal") return std::nullopt;
    if (c.name == "proposal_accept" || c.name == "proposal_reject") return makeError("not_allowed", "Only the user decides about proposals here.", "Ask the user to press Tab to accept or Esc to reject. Your own proposal can be taken back with \"proposal\" and {\"action\": \"withdraw\"}.");
    if (!staysInProposal(c)) return makeError("not_allowed", "The user has set AIs to \"suggest\", and " + c.name + " cannot be part of a proposal.", "Ask the user to do it.");
    if (context.isProposal()) return std::nullopt;
    return makeError("not_allowed", "The user wants to see changes as proposals first.", "Start one with the command \"proposal\" and {\"action\": \"begin\", \"title\": \"...\"}, make your edits, then {\"action\": \"submit\"}.");
}

AiAccess::AiAccess(Session& session) {
    for (const auto& owned : session.commands().all()) {
        Command& c = *owned;
        if (isAlwaysHarmless(c)) continue;
        kept_.push_back({&c, c.run, c.runAsync});
        if (c.run) c.run = [command = &c, run = c.run](CommandContext& context, const Args& args) -> CommandResult {
            if (auto no = refusal(*command, context, args)) return std::move(*no);
            return run(context, args);
        };
        if (c.runAsync) c.runAsync = [command = &c, run = c.runAsync](CommandContext& context, const Args& args, CommandDone done) {
            if (auto no = refusal(*command, context, args)) done(std::move(*no));
            else run(context, args, std::move(done));
        };
    }
}

AiAccess::~AiAccess() {
    for (auto& k : kept_) {
        k.command->run = std::move(k.run);
        k.command->runAsync = std::move(k.runAsync);
    }
}

}  // namespace bitlody::ui
