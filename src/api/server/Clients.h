#pragma once
// Who is connected, and by which name the song history and the activity list know them.
//
// MCP has no connections any more, so a client is known by whatever identifies it best: the process of
// bitlody-cli that connects it, the session id of the older protocol, or only its name. Two windows of the
// same program get different names ("Claude Code", "Claude Code 2"), because undo, proposals and turns
// belong to a name. Thread safe.
#include "api/ApiServer.h"

#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace bitlody::server {

struct Caller {
    std::string key;                        // the same for all requests of one running client
    std::string session;                    // MCP session id, empty in the newer protocol
    std::string name, version;              // name as people know it: "Claude Code"
};

// "codex-mcp-client" -> "Codex". The title counts when the client sends one.
std::string clientName(const std::string& name, const std::string& title);

class ClientTable {
public:
    static constexpr double kRecentSeconds = 300.0;

    // Notes a sign of life at `now` (seconds since 1970). With `call` the client runs a command; it gets its
    // final name then, not before, because some clients start a second copy of themselves only to look around.
    std::string seen(const Caller& caller, bool call, double now);
    void left(const std::string& key);      // said goodbye: its name is free again
    std::vector<ApiClient> recent(double now) const;

    std::function<void()> changed;          // a client came, left or ran a command; called on any thread. Set once, before use

private:
    struct Entry {
        std::string key, base;              // base: the name without a number
        ApiClient client;
        bool named = false, gone = false;
    };
    std::string freeName(const Entry& entry, double now) const;
    mutable std::mutex mutex_;
    std::vector<Entry> entries_;
};

}  // namespace bitlody::server
