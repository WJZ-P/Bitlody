#pragma once
// What the application commands and the server remember between calls: turns and checkpoints of the
// history, which proposal each AI works on, what an AI should hear with its next answer, and commands that
// outlive the request that started them. Message thread only.
//
// It belongs to the commands that registerAppCommands() adds, so it lives exactly as long as the registry.
#include "api/ApiServer.h"
#include "api/Session.h"
#include "api/server/HistoryTools.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::server {

// Something that happened behind the back of an AI. It is told once, with the next answer.
struct Notice {
    std::string text;
    bool stopsEdit = false;                 // the next edit would go somewhere unexpected: refuse it and tell why
};

struct AiState {                            // one per name
    std::string proposal;                   // id of the proposal its edits go to, empty = the song
    std::uint64_t seenEntry = 0;            // the newest history entry at its last call
    bool known = false;                     // has called before
    std::vector<Notice> notices;
};

struct RunningCall {
    std::shared_ptr<CallControl> control;
    std::string client, command;
    std::vector<std::function<void(const CommandResult&)>> waiting;   // activity_result
    bool delivered = false;
    std::optional<CommandResult> result;    // finished after the caller had stopped waiting
    double finishedAt = 0.0;
};

class AppState : public std::enable_shared_from_this<AppState> {
public:
    static AppState* of(Session& session);  // null when registerAppCommands() was not called

    void attach(Session& session);          // starts to follow the song; cheap when it already does
    HistoryNotes& notes(CommandContext& context);           // of the song or of the proposal that is edited
    AiState& ai(const std::string& name) { return ais_[name]; }
    // The proposal behind a context, null when the song itself is edited.
    static Proposal* proposalOf(CommandContext& context);

    // While one of these exists, undo and proposal decisions are the doing of `name` and no news for it.
    class Acting {
    public:
        Acting(AppState& state, std::string name) : state_(state), previous_(std::move(state.acting_)) { state_.acting_ = std::move(name); }
        ~Acting() { state_.acting_ = std::move(previous_); }
        Acting(const Acting&) = delete;
        Acting& operator=(const Acting&) = delete;

    private:
        AppState& state_;
        std::string previous_;
    };

    std::map<std::uint64_t, RunningCall> calls;             // by activity id
    // A command has ended after its caller stopped waiting. Keeps the result for a while.
    void keepResult(std::uint64_t activity, CommandResult result);

private:
    void tellAll(const Notice& notice);
    void songChanged(const DocumentChange& change);
    void proposalChanged(const Proposal& proposal);
    Session* session_ = nullptr;
    std::map<std::string, HistoryNotes> notes_;             // "" = the song, else the id of a proposal
    std::map<std::string, AiState> ais_;
    std::set<std::string> decided_;                         // proposals whose end is known
    std::string acting_;
    std::vector<Connection> connections_;
};

// Makes a call the one that currentCall() returns while a command is being started.
class CurrentCallScope {
public:
    explicit CurrentCallScope(std::shared_ptr<CallControl> call) : previous_(std::exchange(bitlody::detail::currentCallSlot, std::move(call))) {}
    ~CurrentCallScope() { bitlody::detail::currentCallSlot = std::move(previous_); }
    CurrentCallScope(const CurrentCallScope&) = delete;
    CurrentCallScope& operator=(const CurrentCallScope&) = delete;

private:
    std::shared_ptr<CallControl> previous_;
};

}  // namespace bitlody::server
