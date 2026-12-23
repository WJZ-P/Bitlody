#pragma once
// Internal to src/api/server: the application commands, one registration function per file.
// AppCommands.cpp calls them; everybody else uses registerAppCommands() from api/Session.h.
#include "api/Session.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace bitlody::server {

class AppState;
using StatePtr = std::shared_ptr<AppState>;

// A type with a name, because AppState::of() finds the state of a session through this command.
struct ProposalCommand {
    StatePtr state;
    CommandResult operator()(CommandContext& context, const Args& args) const;
};

void addHistoryCommands(CommandRegistry& registry, const StatePtr& state);      // history, edit_undo, edit_redo
void addProposalCommands(CommandRegistry& registry, const StatePtr& state);     // proposal, proposal_accept, proposal_reject
void addActivityCommands(CommandRegistry& registry, const StatePtr& state);     // activity_...
void addRunCommands(CommandRegistry& registry);                                 // command_...
void addSongFileCommands(CommandRegistry& registry);                            // song_new, song_open, song_save...
void addUiCommands(CommandRegistry& registry);                                  // ui_...
void addProgramCommands(CommandRegistry& registry);                             // app_..., settings_..., guide, client_setup

// ---- Shared by these files
// `text` is what an AI reads, `data` what a program gets.
CommandResult answer(std::string text, Json data = Json::object());
std::string okText(const Document& document, const std::string& text);          // "ok rev 413 | took back ..."
std::string whoText(const Actor& who, const Actor& reader);                     // "you", "the user", "Codex", "Bitlody"
// Takes back history entries for the caller and tells what has changed; `what` names them in the answer.
CommandResult takeBackAndTell(CommandContext& context, AppState& state, std::vector<std::size_t> positions, const std::string& what);
// After a change to a proposal that did not come from an edit command.
void touchProposal(CommandContext& context);

}  // namespace bitlody::server
