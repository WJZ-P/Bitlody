#pragma once
// The local server that lets other programs, above all AIs, control Bitlody:
//   POST/GET/DELETE /mcp   Model Context Protocol (Streamable HTTP)
//   POST /rpc              JSON-RPC 2.0, one method per command
//   GET  /events           server-sent events: song changes, transport, activity
//   GET  /                 a small human-readable status and documentation page
// Listens on 127.0.0.1 only and rejects browser requests from other origins. Everything except the page
// asks for the token ("Authorization: Bearer <token>"), because other programs and other users of this
// computer can reach 127.0.0.1 too, and commands write files. bitlody-cli finds port and token by itself.
//
// The rest of this file is for code that runs commands for an AI (the built-in assistant) and for
// commands that take long.
#include "api/Command.h"
#include "core/Document.h"
#include "core/Signal.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody {

class Session;

struct ApiClient {
    std::string session;            // MCP session id
    std::string name, version;      // from the MCP handshake, "Claude Code"
    double connectedAt = 0.0, lastSeen = 0.0;
    int calls = 0;
};

class ApiServer {
public:
    // Tries `port` first and then the next free one.
    ApiServer(Session& session, int port);
    ~ApiServer();

    bool isRunning() const noexcept;
    int port() const noexcept;
    std::string url() const;                            // "http://127.0.0.1:8737/mcp"
    std::string error() const;                          // why it is not running
    std::vector<ApiClient> clients() const;             // seen during the last minutes
    Signal<> clientsChanged;                            // message thread

    // ---- Additions. A busy port is tried again for some seconds before the server moves to the next one,
    // because Windows keeps a port for a while after a restart; isRunning() is false meanwhile.
    std::string token() const;                          // what clients must send; the same after a restart
    std::string notice() const;                         // running, but the user should know: the port has moved
    Signal<> stateChanged;                              // isRunning(), port(), error() or notice() changed; message thread

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ------------------------------------------------------------------------ running commands for an AI
// Like Session::runAs(), and what the server itself uses: edits go to the proposal the AI has open (see the
// "proposal" command), and the answer mentions what the user changed or undid since the last call. When the
// user has decided about the open proposal in the meantime, the next edit is refused once, so that it does
// not land in the song by surprise. Message thread.
void runForAi(Session& session, const Actor& actor, const std::string& command, Json params, CommandDone done);

// ------------------------------------------------------------------------------- commands that take long
// Lets a command tell its caller how far it is, and hear that the caller has given up:
//
//     c.runAsync = [](CommandContext& context, const Args& args, CommandDone done) {
//         const auto call = currentCall();          // only valid here, so keep it
//         ... from time to time, on any thread:
//         call->report(0.4, "rendering");           // AIs and the activity list see it
//         if (call->cancelled) job->cancelled = true;
//     };
//
// A caller waits about 45 seconds. Then it is told that the command goes on, and fetches the result later
// with the command "activity_result", so long commands need no job handling of their own.
struct CallControl {
    std::atomic<bool> cancelled{false};
    std::atomic<float> fraction{-1.0f};             // 0..1, negative = unknown
    std::atomic<std::uint64_t> activity{0};         // its entry in the activity log, 0 = none
    std::function<void(double fraction, const std::string& text)> onProgress;   // set by whoever starts the command, before it starts

    void report(double value, const std::string& text = {}) {
        fraction = static_cast<float>(value);
        if (onProgress) onProgress(value, text);
    }
};

namespace detail {
inline std::shared_ptr<CallControl> currentCallSlot;    // message thread
}

// The call whose command is being started. Commands run by the user get one that nobody listens to.
inline std::shared_ptr<CallControl> currentCall() { return detail::currentCallSlot ? detail::currentCallSlot : std::make_shared<CallControl>(); }

// How far a running entry of the activity log is, 0..1; negative when unknown or not running. Message thread.
double activityProgress(Session& session, std::uint64_t activity);

}  // namespace bitlody
