#include "ui/main/AiAccess.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace bitlody::ui {

namespace {

// Commands that are no edits and still leave something behind.
constexpr std::array<std::string_view, 11> kLasting = {"settings_set", "app_quit", "audio_device_set", "midi_input_set", "plugin_scan", "plugin_favourite", "plugin_folder_add", "plugin_folder_remove",
                                                       "edit_undo", "edit_redo", "transport_record"};

bool mayChangeSomething(const Command& c) { return c.kind == CommandKind::edit || c.kind == CommandKind::file || c.name == "history" || std::find(kLasting.begin(), kLasting.end(), c.name) != kLasting.end(); }

// One command does all about the history; reading it is always fine.
bool changesSomething(const Command& c, const Args& args) {
    if (c.name != "history") return mayChangeSomething(c);
    const std::string action = args.text("action");
    return action == "undo" || action == "redo" || action == "revert" || action == "restore";
}

}  // namespace

std::optional<Error> AiAccess::refusal(const Command& c, const CommandContext& context, const Args& args) {
    if (!context.actor.isAi()) return std::nullopt;
    const auto access = context.session.settings().get<std::string>("ai.access", "full");
    if (access == "read" && (changesSomething(c, args) || c.name == "proposal"))
        return makeError("not_allowed", "The user has set AIs to \"look only\": you can read, play and analyse the song, but not change anything.", "Tell the user what you would do. The user can allow changes under Settings > AI.");
    if (access == "propose" && changesSomething(c, args) && !context.isProposal())
        return makeError("not_allowed", "The user wants to see changes as proposals first.", "Start one with the command \"proposal\" and {\"action\": \"begin\", \"title\": \"...\"}, make your edits, then {\"action\": \"submit\"}.");
    return std::nullopt;
}

AiAccess::AiAccess(Session& session) {
    for (const auto& owned : session.commands().all()) {
        Command& c = *owned;
        if (!mayChangeSomething(c) && c.name != "proposal") continue;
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
