// Who may talk to the server at all, and what malformed requests do to it.
#include "Support.h"

#include <chrono>
#include <future>
#include <random>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::test;
using namespace std::string_literals;

namespace {
const std::string kPing = R"({"jsonrpc":"2.0","id":1,"method":"ping"})";
int errorCode(const HttpReply& r) { return r.json().is_object() && r.json().contains("error") ? r.json()["error"]["code"].get<int>() : 0; }
}  // namespace

TEST_CASE("Guard: token", "[guard]") {
    App app;
    const std::string token = app.server().token();
    CHECK(token.size() >= 32);
    CHECK(app.post("/mcp", kPing).status == 200);
    for (const char* path : {"/mcp", "/rpc", "/events", "/status", "/nothing"}) {
        const auto none = app.send({"GET", path, {}, {{"Authorization", ""}}, {}});
        INFO(path);
        CHECK(none.status == 401);
        CHECK(none.headers.at("www-authenticate") == "Bearer");
        CHECK(none.body.find("needs a token") != std::string::npos);
    }
    for (const std::string& wrong : std::vector<std::string>{"Bearer x", "Bearer " + token + "0", "Bearer " + token.substr(1), "Basic " + token, token, "Bearer"}) {
        const auto r = app.post("/mcp", kPing, {{"Authorization", wrong}});
        INFO(wrong);
        CHECK(r.status == 401);
        CHECK(r.body.find("Settings > AI") != std::string::npos);        // clients show this to the user
    }
    CHECK(app.post("/mcp", kPing, {{"Authorization", "bearer " + token}}).status == 200);
    // Not in the address, where it would end up in logs and histories
    CHECK(app.send({"POST", "/mcp?token=" + token, kPing, {{"Authorization", ""}}, {}}).status == 401);
    // The page for people needs none, and does not give it away
    const auto page = app.send({"GET", "/", {}, {{"Authorization", ""}}, {}});
    CHECK(page.status == 200);
    CHECK(page.body.find(token) == std::string::npos);
}

TEST_CASE("Guard: web pages and foreign names", "[guard]") {
    App app;
    const std::string port = std::to_string(app.port());
    for (const char* host : {"evil.example", "evil.example:80", "127.0.0.1.evil.example", "localhost.evil.example:1", "0.0.0.0", "[::1].evil", "[::1].evil:80", "evil[::1]", "2130706433"}) {
        INFO(host);
        CHECK(app.post("/mcp", kPing, {{"Host", host}}).status == 403);
        CHECK(app.send({"GET", "/", {}, {{"Host", host}}, {}}).status == 403);        // DNS rebinding could read the page
    }
    for (const std::string& host : std::vector<std::string>{"127.0.0.1:" + port, "localhost:" + port, "LOCALHOST", "[::1]:" + port, "127.0.0.1"}) {
        INFO(host);
        CHECK(app.post("/mcp", kPing, {{"Host", host}}).status == 200);
    }
    for (const char* origin : {"https://evil.example", "http://127.0.0.1.evil.example", "null", "http://localhost.evil", "file://", "chrome-extension://abc"}) {
        INFO(origin);
        CHECK(app.post("/mcp", kPing, {{"Origin", origin}}).status == 403);
    }
    for (const char* origin : {"http://127.0.0.1:6274", "http://localhost:3000", "https://localhost"}) {
        INFO(origin);
        CHECK(app.post("/mcp", kPing, {{"Origin", origin}}).status == 200);
    }
    // "No OAuth here": asked before anything else, so it must not depend on the token
    CHECK(app.send({"GET", "/.well-known/oauth-protected-resource", {}, {{"Authorization", ""}}, {}}).status == 404);
    // No answer ever allows other pages to read it
    CHECK(app.post("/mcp", kPing, {{"Origin", "http://localhost:3000"}}).headers.count("access-control-allow-origin") == 0);
}

TEST_CASE("Guard: methods, types and bodies", "[guard]") {
    App app;
    for (const char* method : {"GET", "DELETE", "PUT"}) {
        const auto r = app.send({method, "/mcp", {}, {}, {}});
        INFO(method);
        CHECK(r.status == 405);
        CHECK(r.headers.at("allow") == "POST");
    }
    CHECK(app.get("/nope").status == 404);
    CHECK(app.post("/mcp", kPing, {{"Content-Type", "text/plain"}}).status == 415);
    CHECK(app.post("/mcp", kPing, {{"Content-Type", "application/x-www-form-urlencoded"}}).status == 415);
    CHECK(app.post("/mcp", kPing, {{"Content-Type", "application/json; charset=utf-8"}}).status == 200);

    struct Case { const char *body; int status, code; };
    for (const auto& c : std::vector<Case>{{"[{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}]", 400, -32600},
                                           {"{\"jsonrpc\":", 400, -32700},
                                           {"", 400, -32700},
                                           {"null", 400, -32600},
                                           {"\"ping\"", 400, -32600},
                                           {"{\"jsonrpc\":\"2.0\",\"id\":null,\"method\":\"ping\"}", 400, -32600},
                                           {"{\"jsonrpc\":\"2.0\",\"id\":1.5,\"method\":\"ping\"}", 400, -32600},
                                           {"{\"jsonrpc\":\"2.0\",\"id\":{},\"method\":\"ping\"}", 400, -32600},
                                           {"{\"jsonrpc\":\"1.0\",\"id\":1,\"method\":\"ping\"}", 400, -32600},
                                           {"{\"id\":1,\"method\":\"ping\"}", 400, -32600},
                                           {"{\"jsonrpc\":\"2.0\",\"id\":1}", 400, -32600},
                                           {"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":5}", 400, -32600},
                                           {"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\",\"params\":[1]}", 400, -32600},
                                           {"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"track_add\",\"arguments\":[1]}}", 200, -32602},
                                           {"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":5}}", 200, -32602},
                                           {"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\"}", 200, -32602}}) {
        const auto r = app.post("/mcp", c.body);
        INFO(c.body << " -> " << r.status << " " << r.body);
        CHECK(r.status == c.status);
        CHECK(errorCode(r) == c.code);
    }
    // An answer or a notification expects nothing back
    CHECK(app.post("/mcp", R"({"jsonrpc":"2.0","id":1,"result":{}})").status == 202);
    CHECK(app.post("/mcp", R"({"jsonrpc":"2.0","method":"notifications/whatever"})").status == 202);
    // Nested so deeply that copying it would use up the stack
    const std::string deep(200000, '[');
    CHECK(errorCode(app.post("/mcp", R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"track_add","arguments":{"name":)" + deep)) == -32600);
    CHECK(app.post("/mcp", std::string(17u << 20, ' ')).status == 413);
    CHECK(app.post("/mcp", kPing).status == 200);
}

TEST_CASE("Guard: garbage does not break it", "[guard][fuzz]") {
    App app;
    std::mt19937 random(12345);
    const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(random() % n); };
    const std::vector<std::string> seeds = {
        R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"x","version":"1"}}})",
        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"track_add","arguments":{"name":"Bass","volume":-3},"_meta":{"progressToken":1}}})",
        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"command_run","arguments":{"commands":[{"command":"track_add","params":{"name":"$1.track"}}]}}})",
        R"({"jsonrpc":"2.0","id":"a","method":"tools/call","params":{"name":"history","arguments":{"action":"revert","id":"h1"}}})",
        R"({"jsonrpc":"2.0","id":1,"method":"resources/read","params":{"uri":"bitlody://song"}})",
        R"({"jsonrpc":"2.0","id":1,"method":"prompts/get","params":{"name":"compose","arguments":{"idea":"x"}}})"};
    const std::string bytes = "{}[]\",:0123456789-.\\ntfu\xff\xc3\x80\0 $"s;
    for (int i = 0; i < 400; ++i) {
        std::string body = seeds[pick(seeds.size())];
        for (std::size_t n = 1 + pick(6); n > 0 && !body.empty(); --n) {
            const std::size_t at = pick(body.size());
            if (const auto kind = pick(4); kind == 0) body[at] = bytes[pick(bytes.size())];
            else if (kind == 1) body.erase(at, 1 + pick(8));
            else if (kind == 2) body.insert(at, 1, bytes[pick(bytes.size())]);
            else body.insert(at, body.substr(pick(body.size()), pick(20)));
        }
        const auto r = app.post(i % 3 == 0 ? "/rpc" : "/mcp", body);
        INFO("round " << i << ": " << body << " -> " << r.status << " " << r.body);
        CHECK((r.status == 200 || r.status == 202 || r.status == 400));
        if (!r.body.empty() && r.type == "application/json") CHECK_FALSE(r.json().is_discarded());
    }

    // Below HTTP
    const std::string head = "Host: 127.0.0.1\r\nAuthorization: Bearer " + app.server().token() + "\r\nContent-Type: application/json\r\n";
    for (const std::string& raw : std::vector<std::string>{"\r\n\r\n", "GET\r\n\r\n", "POST /mcp HTTP/9.9\r\n\r\n", "POST /mcp HTTP/1.1\r\n" + head + "Content-Length: -5\r\n\r\n", "POST /mcp HTTP/1.1\r\n" + head + "Content-Length: 99999999999999999999\r\n\r\n",
                                   "POST /mcp HTTP/1.1\r\n" + head + "Transfer-Encoding: chunked\r\n\r\nzz\r\n", "POST /mcp HTTP/1.1\r\n" + head + "Content-Length: 5\r\nContent-Length: 6\r\n\r\nhello!", "GET /" + std::string(20000, 'a') + " HTTP/1.1\r\n\r\n",
                                   "GET /status HTTP/1.1\r\nX: " + std::string(20000, 'b') + "\r\n\r\n", std::string(5000, '\0'), "GET /%00%ff%zz?lang=%00 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"}) {
        std::string answer = "(waiting)";
        auto done = std::async(std::launch::async, [&] { answer = sendRaw(app.port(), raw); });
        REQUIRE(pumpUntil([&] { return done.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }, 20000));
        INFO(raw.substr(0, 60) << " -> " << answer.substr(0, 60));
        CHECK(answer.find(" 200 ") == std::string::npos);
    }
    CHECK(app.post("/mcp", kPing).status == 200);
    CHECK(app.user("song_read"));
}
