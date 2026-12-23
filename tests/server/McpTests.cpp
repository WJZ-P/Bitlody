// The protocol as clients see it: literal requests and answers of both generations.
#include "Support.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::test;

namespace {

// Written out as clients send it.
const std::string kMeta = R"("_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientCapabilities":{},"io.modelcontextprotocol/clientInfo":{"name":"t","version":"1"}})";
const std::string kServer = R"("_meta":{"io.modelcontextprotocol/serverInfo":{"name":"bitlody","title":"Bitlody","version":")" BITLODY_VERSION R"("}})";

Headers modernHeaders(const std::string& method, const std::string& name = {}) {
    Headers h = {{"MCP-Protocol-Version", "2026-07-28"}, {"Mcp-Method", method}};
    if (!name.empty()) h.emplace_back("Mcp-Name", name);
    return h;
}

int errorCode(const HttpReply& r) { return r.json().is_object() && r.json().contains("error") ? r.json()["error"]["code"].get<int>() : 0; }

}  // namespace

TEST_CASE("MCP modern: discover, list and call", "[mcp]") {
    App app;
    const auto discover = app.post("/mcp", R"({"jsonrpc":"2.0","id":1,"method":"server/discover","params":{)" + kMeta + "}}", modernHeaders("server/discover"));
    CHECK(discover.status == 200);
    CHECK(discover.type == "application/json");
    const Json found = discover.json();
    CHECK(found["id"] == 1);
    CHECK(found["result"]["resultType"] == "complete");
    CHECK(found["result"]["supportedVersions"] == Json::array({"2026-07-28"}));
    CHECK(found["result"]["capabilities"].dump() == R"({"tools":{},"resources":{},"prompts":{}})");
    CHECK(found["result"]["ttlMs"] == 0);
    CHECK(found["result"]["cacheScope"] == "private");
    CHECK(found["result"]["instructions"].get<std::string>().size() > 300);
    CHECK(found["result"]["instructions"].get<std::string>().size() < 4096);      // Claude Code cuts longer ones

    const auto call = app.post("/mcp", R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"track_add","arguments":{"name":"Bass"},)" + kMeta + "}}", modernHeaders("tools/call", "track_add"));
    CHECK(call.status == 200);
    const std::string id = app.song().project().tracks.at(0)->id.str();
    CHECK(call.body == R"({"jsonrpc":"2.0","id":3,"result":{"resultType":"complete","content":[{"type":"text","text":"Added track )" + id + R"( \"Bass\""}],)" + kServer + "}}");
    CHECK(app.trackNames() == std::vector<std::string>{"Bass"});
    CHECK(app.song().history().back().actor == Actor::ai("t"));
    CHECK(call.headers.count("mcp-session-id") == 0);

    // Names outside ASCII, or simply encoded ones
    CHECK(app.post("/mcp", R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"track_add","arguments":{"name":"贝斯"},)" + kMeta + "}}", modernHeaders("tools/call", "=?base64?dHJhY2tfYWRk?=")).status == 200);
    CHECK(app.trackNames().back() == "贝斯");
}

TEST_CASE("MCP modern: what is refused, and how", "[mcp]") {
    App app;
    const auto send = [&](const std::string& method, const std::string& params, Headers headers) {
        return app.post("/mcp", R"({"jsonrpc":"2.0","id":7,"method":")" + method + R"(","params":)" + params + "}", std::move(headers));
    };
    const std::string call = R"({"name":"track_add","arguments":{"name":"x"},)" + kMeta + "}";

    SECTION("no _meta") {
        const auto r = send("tools/list", "{}", modernHeaders("tools/list"));
        CHECK(r.status == 400);
        CHECK(errorCode(r) == -32602);
        CHECK(r.json()["id"] == 7);
    }
    SECTION("header and body differ") {
        const auto r = send("tools/call", call, modernHeaders("tools/call", "song_read"));
        CHECK(r.status == 400);
        CHECK(errorCode(r) == -32020);
        CHECK(r.json()["error"]["message"] == "Header mismatch: Mcp-Name header value 'song_read' does not match body value 'track_add'");
        CHECK(errorCode(send("tools/call", call, modernHeaders("Tools/Call", "track_add"))) == -32020);
        CHECK(errorCode(send("tools/call", call, modernHeaders("tools/call"))) == -32020);
        CHECK(errorCode(send("tools/list", "{" + kMeta + "}", {{"MCP-Protocol-Version", "2026-07-28"}})) == -32020);
        CHECK(errorCode(send("tools/list", "{" + kMeta + "}", {{"MCP-Protocol-Version", "2025-11-25"}, {"Mcp-Method", "tools/list"}})) == -32020);
        CHECK(app.trackNames().empty());
    }
    SECTION("another version") {
        const auto r = send("tools/list", R"({"_meta":{"io.modelcontextprotocol/protocolVersion":"2030-01-01","io.modelcontextprotocol/clientCapabilities":{}}})", {{"MCP-Protocol-Version", "2030-01-01"}, {"Mcp-Method", "tools/list"}});
        CHECK(r.status == 400);
        CHECK(errorCode(r) == -32022);
        CHECK(r.json()["error"]["data"].dump() == R"({"supported":["2026-07-28"],"requested":"2030-01-01"})");
    }
    SECTION("methods of the other generation") {
        for (const char* method : {"ping", "initialize", "logging/setLevel", "subscriptions/listen"}) {
            const auto r = send(method, "{" + kMeta + "}", modernHeaders(method));
            CHECK(r.status == 404);
            CHECK(errorCode(r) == -32601);
        }
    }
    SECTION("unknown things") {
        const auto tool = send("tools/call", R"({"name":"nope","arguments":{},)" + kMeta + "}", modernHeaders("tools/call", "nope"));
        CHECK(tool.status == 200);
        CHECK(errorCode(tool) == -32602);
        const auto resource = send("resources/read", R"({"uri":"song://x",)" + kMeta + "}", modernHeaders("resources/read", "song://x"));
        CHECK(resource.status == 200);
        CHECK(errorCode(resource) == -32602);
        for (const char* list : {"tools/list", "resources/list", "resources/templates/list", "prompts/list"}) CHECK(errorCode(send(list, R"({"cursor":"zzz",)" + kMeta + "}", modernHeaders(list))) == -32602);
    }
}

TEST_CASE("MCP legacy: initialize, call, ping", "[mcp]") {
    App app;
    const auto hello = app.post("/mcp", R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"claude-code","version":"2.1"}}})");
    CHECK(hello.status == 200);
    const Json result = hello.json()["result"];
    CHECK(result["protocolVersion"] == "2025-06-18");
    CHECK(result["serverInfo"]["name"] == "bitlody");
    CHECK_FALSE(result.contains("resultType"));
    const std::string session = hello.headers.at("mcp-session-id");
    CHECK(session.size() == 32 + 1 + std::string("Claude%20Code").size());
    CHECK(session.substr(32) == ".Claude%20Code");

    const Headers headers = {{"MCP-Protocol-Version", "2025-06-18"}, {"Mcp-Session-Id", session}};
    const auto initialized = app.post("/mcp", R"({"jsonrpc":"2.0","method":"notifications/initialized"})", headers);
    CHECK(initialized.status == 202);
    CHECK(initialized.body.empty());

    const auto call = app.post("/mcp", R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"track_add","arguments":{"name":"Bass"}}})", headers);
    const std::string id = app.song().project().tracks.at(0)->id.str();
    CHECK(call.body == R"({"jsonrpc":"2.0","id":2,"result":{"content":[{"type":"text","text":"Added track )" + id + R"( \"Bass\""}]}})");
    CHECK(app.song().history().back().actor.name == "Claude Code");      // known from the session id alone

    CHECK(app.post("/mcp", R"({"jsonrpc":"2.0","id":"a","method":"ping"})", headers).body == R"({"jsonrpc":"2.0","id":"a","result":{}})");
    CHECK(app.post("/mcp", R"({"jsonrpc":"2.0","id":5,"method":"tools/list"})").status == 200);        // Gemini sends no version header
    const auto logging = app.post("/mcp", R"({"jsonrpc":"2.0","id":7,"method":"logging/setLevel","params":{"level":"info"}})", headers);
    CHECK(logging.status == 200);
    CHECK(errorCode(logging) == -32601);
    CHECK(app.post("/mcp", R"({"jsonrpc":"2.0","id":6,"method":"tools/list"})", {{"MCP-Protocol-Version", "1999-01-01"}}).status == 400);
    CHECK(errorCode(app.post("/mcp", R"({"jsonrpc":"2.0","id":8,"method":"resources/read","params":{"uri":"x"}})", headers)) == -32002);
    // mcp-remote sends this header on legacy requests too; it must not decide anything
    CHECK(app.post("/mcp", R"({"jsonrpc":"2.0","id":9,"method":"ping"})", {{"Mcp-Method", "ping"}}).status == 200);

    const auto old = app.post("/mcp", R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"t","version":"1"}}})");
    CHECK(old.json()["result"]["protocolVersion"] == "2025-11-25");
}

TEST_CASE("MCP: a session outlives a restart of the app", "[mcp]") {
    std::string session;
    {
        App app;
        session = app.post("/mcp", R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"my-tool","title":"我的工具","version":"1"}}})").headers.at("mcp-session-id");
    }
    App app;
    const auto call = app.post("/mcp", R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"track_add","arguments":{"name":"Bass"}}})", {{"Mcp-Session-Id", session}});
    CHECK(call.status == 200);
    CHECK(app.song().history().back().actor.name == "我的工具");
}

TEST_CASE("MCP: the tool list is what an AI needs", "[mcp]") {
    App app;
    const Json tools = app.modern("tools/list").json()["result"]["tools"];
    std::vector<std::string> names;
    for (const auto& t : tools) {
        INFO(t.dump());
        const std::string name = t["name"];
        names.push_back(name);
        CHECK(name.size() <= 48);
        CHECK_FALSE(t["title"].get<std::string>().empty());
        CHECK(t["description"].get<std::string>().size() > 20);
        CHECK(t["inputSchema"]["type"] == "object");
        CHECK_FALSE(t["inputSchema"].contains("anyOf"));
        CHECK(t["inputSchema"].dump().size() < 5000);           // Codex shortens larger ones
        for (const char* hint : {"readOnlyHint", "destructiveHint", "idempotentHint", "openWorldHint"}) CHECK(t["annotations"][hint].is_boolean());
        CHECK_FALSE(t.contains("outputSchema"));
    }
    for (const char* mine : {"history", "proposal", "command_search", "command_run"}) CHECK(std::find(names.begin(), names.end(), mine) != names.end());
    for (const char* advanced : {"edit_undo", "settings_set", "song_open", "ui_input", "command_list"}) CHECK(std::find(names.begin(), names.end(), advanced) == names.end());
    // The same list in both generations, always in the same order
    CHECK(app.legacy({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"}}).json()["result"]["tools"] == tools);
    const auto annotations = [&](const std::string& name) {
        for (const auto& t : tools)
            if (t["name"] == name) return t["annotations"];
        return Json();
    };
    CHECK(annotations("song_read")["readOnlyHint"] == true);
    CHECK(annotations("track_add")["readOnlyHint"] == false);
    CHECK(annotations("track_add")["destructiveHint"] == false);      // can be undone
}

TEST_CASE("MCP: results as content blocks", "[mcp]") {
    App app;
    SECTION("text, warnings, data") {
        CHECK(app.text("track_add", {{"name", "Loud"}, {"volume", 9}}).find("\n! this is loud") != std::string::npos);
        const std::string id = app.song().project().tracks.at(0)->id.str();
        CHECK(app.text("track_rename", {{"track", id}, {"name", "Kick"}}) == R"({"track":")" + id + "\"}");      // no text: the data
        CHECK(app.text("track_volume", {{"track", id}, {"db", -3}}) == "ok");                                   // no data either
    }
    SECTION("pictures") {
        const Json content = app.tool("picture")["content"];
        REQUIRE(content.size() == 3);
        CHECK(content[0]["text"] == "a picture");
        CHECK(content[1]["text"] == "ten by ten");
        CHECK(content[2]["type"] == "image");
        CHECK(content[2]["mimeType"] == "image/png");
        CHECK(content[2]["data"].get<std::string>().rfind("iVBORw0KGgo", 0) == 0);
    }
    SECTION("errors are results that the AI can read") {
        const Json missing = app.tool("track_add");
        CHECK(missing["isError"] == true);
        CHECK(textOf(missing) == "track_add: missing parameter \"name\". Nothing was changed.\nName of the new track");
        const Json wrong = app.tool("track_rename", {{"track", "t99"}, {"name", "x"}});
        CHECK(textOf(wrong) == "There is no track t99. Nothing was changed.\nsong_read lists the tracks.");
        const Json half = app.tool("half_done");
        CHECK(half["isError"] == true);
        CHECK(textOf(half) == "Something went wrong half-way. Nothing was changed.");
        CHECK(app.song().project().name != "broken");
        CHECK(textOf(app.tool("throws")).find("bad luck") != std::string::npos);
        CHECK(app.song().history().empty());
    }
    SECTION("long answers are cut at the end, and say so at the top") {
        const std::string text = app.text("big", {{"chars", 100000}});
        CHECK(text.size() < 40300);
        CHECK(text.rfind("! This answer had 1000", 0) == 0);
        CHECK_NOTHROW(Json(text).dump());       // no character was cut in half
        CHECK(app.text("big", {{"chars", 30000}})[0] != '!');
    }
}

TEST_CASE("MCP: resources and prompts", "[mcp]") {
    App app;
    const Json resources = app.modern("resources/list").json()["result"]["resources"];
    REQUIRE(resources.size() == 3);
    const auto read = [&](const std::string& uri) { return app.modern("resources/read", {{"uri", uri}}).json()["result"]; };
    for (const auto& r : resources) {
        const Json result = read(r["uri"]);
        INFO(r.dump());
        CHECK(result["contents"][0]["uri"] == r["uri"]);
        CHECK(result["contents"][0]["mimeType"] == r["mimeType"]);
        CHECK_FALSE(result["contents"][0]["text"].get<std::string>().empty());
        CHECK(result["ttlMs"] == 0);
        CHECK(result["cacheScope"] == "private");
    }
    REQUIRE(app.ai("track_add", {{"name", "Lead"}}));
    CHECK(read("bitlody://song")["contents"][0]["text"].get<std::string>().find("Lead") != std::string::npos);
    CHECK(read("bitlody://commands")["contents"][0]["text"].get<std::string>().find("edit_undo") != std::string::npos);
    CHECK(app.modern("resources/templates/list").json()["result"]["resourceTemplates"].empty());
    const Json legacy = app.legacy({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "resources/read"}, {"params", {{"uri", "bitlody://song"}}}}).json()["result"];
    CHECK_FALSE(legacy.contains("ttlMs"));

    const Json prompts = app.modern("prompts/list").json()["result"]["prompts"];
    CHECK(prompts.size() >= 3);
    for (const auto& p : prompts) CHECK(p["arguments"].size() == 1);
    const Json compose = app.modern("prompts/get", {{"name", "compose"}, {"arguments", {{"idea", "a sad waltz"}}}}).json()["result"];
    CHECK(compose["messages"][0]["role"] == "user");
    CHECK(compose["messages"][0]["content"]["text"].get<std::string>().find("a sad waltz") != std::string::npos);
    CHECK(errorCode(app.modern("prompts/get", {{"name", "compose"}})) == -32602);        // the argument is required
    CHECK(errorCode(app.modern("prompts/get", {{"name", "nope"}})) == -32602);
    CHECK(app.modern("prompts/get", {{"name", "mix_review"}}).status == 200);
}

TEST_CASE("MCP: who is calling", "[mcp][clients]") {
    App app;
    int changes = 0;
    const auto connection = app.server().clientsChanged.connect([&] { ++changes; });
    app.modern("server/discover", Json::object(), "claude-code");
    pump(20);
    REQUIRE(app.server().clients().size() == 1);
    CHECK(app.server().clients()[0].name == "Claude Code");
    CHECK(app.server().clients()[0].calls == 0);
    CHECK(changes >= 1);
    app.modern("tools/call", {{"name", "song_read"}, {"arguments", Json::object()}}, "claude-code");
    CHECK(app.server().clients()[0].calls == 1);

    // Two windows of one program: bitlody-cli tells them apart
    const auto bridged = [&](const std::string& id) {
        return app.legacy({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", "track_add"}, {"arguments", {{"name", "x"}}}}}},
                          {{"Bitlody-Client", Json{{"id", id}, {"name", "codex-mcp-client"}, {"version", "0.180"}}.dump()}});
    };
    CHECK(bridged("aaaa").status == 200);
    CHECK(app.song().history().back().actor.name == "Codex");
    CHECK(bridged("bbbb").status == 200);
    CHECK(app.song().history().back().actor.name == "Codex 2");
    CHECK(bridged("aaaa").status == 200);
    CHECK(app.song().history().back().actor.name == "Codex");
    CHECK(app.server().clients().size() == 3);
    // The second one says goodbye; its name is free again
    CHECK(app.get("/status?bye=1", {{"Bitlody-Client", R"({"id":"bbbb"})"}}).status == 200);
    CHECK(app.server().clients().size() == 2);
    CHECK(bridged("cccc").status == 200);
    CHECK(app.song().history().back().actor.name == "Codex 2");
}
