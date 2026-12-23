#pragma once
// One request to the server of Bitlody. httplib stays inside the .cpp file.
#include "api/server/Discovery.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::cli {

struct Reply {
    int status = 0;                     // 0 = no answer; `problem` says why
    bool sent = false;                  // false: nobody was there, so nothing can have happened
    std::string type, body;             // of an event stream only what was not handed to `onEvent`
    std::string session;                // "Mcp-Session-Id"
    std::string problem;

    bool isStream() const { return type.compare(0, 17, "text/event-stream") == 0; }
};

struct Outgoing {
    std::string method = "GET", path, body;
    std::vector<std::pair<std::string, std::string>> headers;       // more than the usual ones
    int connectMs = 2000, readMs = 60000;       // the server sends a sign of life every 15 seconds
    // Each event of a stream as it comes; `type` is empty for plain messages. False ends the connection.
    std::function<bool(const std::string& type, const std::string& data)> onEvent;
};

class Exchange {
public:
    Exchange();
    ~Exchange();
    Reply run(const server::Discovery& to, const Outgoing& what);
    void stop();                        // any thread: hangs up, also before run()

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

inline Reply request(const server::Discovery& to, const Outgoing& what) { return Exchange().run(to, what); }

}  // namespace bitlody::cli
