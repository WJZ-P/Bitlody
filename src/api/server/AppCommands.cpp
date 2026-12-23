#include "api/server/AppState.h"
#include "api/server/Commands.h"

namespace bitlody {

void registerAppCommands(CommandRegistry& registry) {
    const auto state = std::make_shared<server::AppState>();
    server::addHistoryCommands(registry, state);
    server::addProposalCommands(registry, state);
    server::addRunCommands(registry);
    server::addActivityCommands(registry, state);
    server::addSongFileCommands(registry);
    server::addUiCommands(registry);
    server::addProgramCommands(registry);
}

namespace server {

CommandResult answer(std::string text, Json data) {
    CommandOutput out(std::move(data));
    out.text = std::move(text);
    return out;
}

std::string okText(const Document& document, const std::string& text) { return "ok rev " + std::to_string(document.revision()) + " | " + text; }

std::string whoText(const Actor& who, const Actor& reader) {
    if (who == reader) return "you";
    return who.isAi() ? who.name : who.kind == Actor::Kind::user ? "the user" : "Bitlody";
}

}  // namespace server
}  // namespace bitlody
