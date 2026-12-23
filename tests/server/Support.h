#pragma once
// A complete session with a real server inside the test program. The test itself is the message thread, so
// requests are sent from other threads while it keeps the message loop running.
//
//     App app;
//     const auto reply = app.post("/rpc", R"({"jsonrpc":"2.0","id":1,"method":"track_add","params":{"name":"Bass"}})");
//     CHECK(reply.json()["result"]["data"]["track"] == "t2");
//
// The song commands here are small stand-ins; the real ones belong to another module.
#include "api/ApiServer.h"
#include "api/Session.h"

#include <catch_amalgamated.hpp>
#include <juce_events/juce_events.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::test {

using Headers = std::vector<std::pair<std::string, std::string>>;

struct HttpReply {
    int status = 0;                         // 0 = no answer at all
    std::string type, body;
    std::map<std::string, std::string> headers;     // names in lower case

    Json json() const { return Json::parse(body, nullptr, false); }
    std::vector<Json> events() const;       // the data of server-sent events
    Json answer() const;                    // the last JSON-RPC message, whether it came plain or as an event
};

struct HttpCall {
    std::string method = "POST", path = "/mcp", body;
    Headers headers;
    std::function<bool(const std::string& chunk)> receive;  // sees the body as it comes; false hangs up
};
HttpReply sendHttp(int port, const HttpCall& call);         // blocking, any thread but the message thread
std::string sendRaw(int port, const std::string& bytes);    // whatever comes back, for malformed requests

void startJuce();                           // once per program
// Keeps the message loop running until `done`, at most `milliseconds`. False when the time was not enough.
bool pumpUntil(const std::function<bool()>& done, int milliseconds = 10000);
void pump(int milliseconds);

// An answer that is on its way. When a test ends early this keeps the message loop running until it has
// come, because the server needs the message thread to answer.
class Pending {
public:
    explicit Pending(std::future<HttpReply> f) : future_(std::move(f)) {}
    Pending(Pending&&) = default;
    Pending& operator=(Pending&&) = default;
    ~Pending();

    bool ready() const { return future_.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }
    HttpReply get() { return future_.get(); }       // only when ready

private:
    std::future<HttpReply> future_;
};

// A folder that disappears with the test.
class TempFolder {
public:
    TempFolder();
    ~TempFolder() { folder.deleteRecursively(); }
    const juce::File folder;
};

struct AppOptions {
    juce::File settingsDir;
    int port = 0;                           // 0 = any free one
    bool server = true;
    double patience = 45.0;                 // seconds until a caller is told to come back later
    std::function<void(Session&)> prepare;  // before the server starts, e.g. for more commands
};

class App {
public:
    explicit App(AppOptions options = {});
    ~App();

    Session& session() noexcept { return *session_; }
    Document& song() noexcept { return session_->document(); }
    ApiServer& server() noexcept { return *session_->server(); }
    int port() noexcept { return session_->server()->port(); }

    // Sends with the token and the usual headers, which `headers` may replace.
    Pending start(HttpCall call);
    HttpReply send(HttpCall call);
    HttpReply post(const std::string& path, const std::string& body, Headers headers = {}) { return send({"POST", path, body, std::move(headers), {}}); }
    HttpReply get(const std::string& path, Headers headers = {}) { return send({"GET", path, {}, std::move(headers), {}}); }

    // MCP in one line. `tool` returns the "result" member of a legacy call.
    HttpReply modern(const std::string& method, Json params = Json::object(), const std::string& client = "t");
    HttpReply legacy(const Json& message, Headers headers = {});
    Json tool(const std::string& name, Json arguments = Json::object(), const std::string& client = "t");
    std::string text(const std::string& name, Json arguments = Json::object(), const std::string& client = "t");    // the first text block

    // Without HTTP: as an AI, or as the user.
    CommandResult ai(const std::string& name, Json params = Json::object(), const std::string& client = "Claude");
    CommandResult user(const std::string& name, Json params = Json::object());

    std::vector<std::string> trackNames();
    std::atomic<int> running{0}, cancelled{0};      // of the command "slow"

private:
    void addSongCommands();
    std::unique_ptr<Session> session_;
};

inline constexpr const char* kVersion = "2026-07-28";
Json modernMeta(const std::string& client = "t");           // the "_meta" member every modern request has
inline std::string textOf(const Json& toolResult) { return toolResult["content"][0]["text"].get<std::string>(); }

}  // namespace bitlody::test
