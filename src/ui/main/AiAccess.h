#pragma once
// What AIs may do, as chosen in the settings ("ai.access"): everything, only suggest, or only look. Checked in front of
// every command that an AI runs, whichever way it came in.
#include "api/Session.h"

#include <functional>
#include <optional>
#include <vector>

namespace bitlody::ui {

class AiAccess final {
public:
    explicit AiAccess(Session& session);
    ~AiAccess();                                    // the commands are again as they were
    AiAccess(const AiAccess&) = delete;
    AiAccess& operator=(const AiAccess&) = delete;

    // Why an AI may not run a command now; nothing when it may.
    static std::optional<Error> refusal(const Command& command, const CommandContext& context, const Args& args);

private:
    struct Kept {
        Command* command;
        std::function<CommandResult(CommandContext&, const Args&)> run;
        std::function<void(CommandContext&, const Args&, CommandDone)> runAsync;
    };
    std::vector<Kept> kept_;
};

}  // namespace bitlody::ui
