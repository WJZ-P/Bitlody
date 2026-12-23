// The Claude Code program, played by a small script, and the door through which it reaches the tools.
#include "assistant/ClaudeCodeProvider.h"
#include "assistant/FakeServer.h"
#include "assistant/Fakes.h"
#include "assistant/HttpCall.h"
#include "assistant/ToolEndpoint.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cstdlib>
#include <iterator>

using namespace bitlody;
using namespace bitlody::assistant;

namespace {

struct Folder {
    const juce::File file = juce::File::createTempFile("bitlody test");      // with a space in the name
    Folder() { file.createDirectory(); }
    ~Folder() { file.deleteRecursively(); }
};

std::string pathOf(const juce::File& f) { return f.getFullPathName().toStdString(); }

// A program that writes down its arguments and its input, and then prints what a file holds.
ClaudeProgram fakeProgram(const juce::File& folder, const std::vector<Json>& lines, const std::string& errors = {}, int exitCode = 0, bool hangs = false) {
    std::string output = "This line is not for us.\n";
    for (const auto& l : lines) output += l.dump() + "\n";
    folder.getChildFile("output.txt").replaceWithText(toJuce(output), false, false, "\n");
    folder.getChildFile("errors.txt").replaceWithText(toJuce(errors), false, false, "\n");
   #if JUCE_WINDOWS
    const auto script = folder.getChildFile("claude.cmd");
    juce::String text = "@echo off\r\ncd /d \"%~dp0\"\r\necho %* > arguments.txt\r\nfindstr \"^\" > input.txt\r\ntype output.txt\r\ntype errors.txt >&2\r\n";
    if (hangs) text << "ping -n 60 127.0.0.1 > nul\r\n";
    text << "exit /b " << exitCode << "\r\n";
   #else
    const auto script = folder.getChildFile("claude");
    juce::String text = "#!/bin/sh\nhere=\"$(dirname \"$0\")\"\nfor a in \"$@\"; do echo \"[$a]\"; done > \"$here/arguments.txt\"\npwd > \"$here/folder.txt\"\ncat > \"$here/input.txt\"\ncat \"$here/output.txt\"\ncat \"$here/errors.txt\" >&2\n";
    if (hangs) text << "sleep 60\n";
    text << "exit " << exitCode << "\n";
   #endif
    script.replaceWithText(text, false, false, nullptr);
    script.setExecutePermission(true);
    ClaudeProgram p;
    p.path = pathOf(script);
    p.version = "2.1.0";
    return p;
}

std::vector<Json> goodRun() {
    return {
        Json{{"type", "system"}, {"subtype", "init"}, {"session_id", "abc"}, {"model", "claude-opus-5-6"}, {"apiKeySource", "none"}, {"mcp_servers", Json::array({Json{{"name", "bitlody"}, {"status", "connected"}}})}},
        Json{{"type", "stream_event"}, {"parent_tool_use_id", nullptr}, {"event", {{"type", "content_block_delta"}, {"index", 0}, {"delta", {{"type", "text_delta"}, {"text", "你"}}}}}},
        Json{{"type", "stream_event"}, {"parent_tool_use_id", nullptr}, {"event", {{"type", "content_block_delta"}, {"index", 0}, {"delta", {{"type", "text_delta"}, {"text", "好"}}}}}},
        Json{{"type", "stream_event"}, {"parent_tool_use_id", nullptr}, {"event", {{"type", "content_block_stop"}, {"index", 0}}}},
        Json{{"type", "stream_event"}, {"parent_tool_use_id", nullptr}, {"event", {{"type", "content_block_start"}, {"index", 1}, {"content_block", {{"type", "tool_use"}, {"name", "mcp__bitlody__song_read"}}}}}},
        Json{{"type", "assistant"}, {"message", {{"model", "claude-opus-5-6"}, {"content", Json::array({Json{{"type", "text"}, {"text", "你好"}}})}}}},
        Json{{"type", "result"}, {"subtype", "success"}, {"is_error", false}, {"result", "你好"}, {"session_id", "abc"}, {"total_cost_usd", 0.02}, {"usage", {{"input_tokens", 5}, {"cache_read_input_tokens", 6}, {"cache_creation_input_tokens", 7}, {"output_tokens", 8}}}},
    };
}

struct Heard {
    std::string text;
    std::vector<std::string> calls;
    std::optional<Result<ModelReply>> result;
    ModelEvents events() {
        ModelEvents e;
        e.onText = [this](const std::string& more) { text += more; };
        e.onCall = [this](const std::string& name) { calls.push_back(name); };
        e.onDone = [this](Result<ModelReply> r) { result = std::move(r); };
        return e;
    }
};

ModelRequest request(const std::string& text) {
    ModelRequest r;
    r.model = "opus";
    r.effort = "low";
    r.system = "Be nice.";
    r.messages.push_back({{"role", "user"}, {"content", Json::array({Json{{"type", "text"}, {"text", text}}})}});
    return r;
}

// One call to the endpoint the way a client makes it.
Json post(const ToolEndpoint& endpoint, const Json& message, int* status = nullptr, const std::string& token = {}) {
    HttpRequest q;
    q.url = endpoint.url();
    q.headers = {{"Content-Type", "application/json"}, {"Accept", "application/json, text/event-stream"}, {"Authorization", "Bearer " + (token.empty() ? endpoint.token() : token)}};
    q.body = message.dump();
    std::string body;
    bool over = false;
    HttpCall::Listener l;
    l.onHead = [&](const HttpHead& h) { if (status) *status = h.status; };
    l.onData = [&](const std::string& piece) { body += piece; };
    l.onEnd = [&] { over = true; };
    HttpCall call(q, std::move(l));
    REQUIRE(waitUntil([&] { return over; }));
    if (const auto data = body.find("data: "); data != std::string::npos) body = body.substr(data + 6);
    return parseJson(body);
}

}  // namespace

TEST_CASE("Claude Code: one turn") {
    juce::ScopedJuceInitialiser_GUI init;
    const Folder folder;
    const juce::File work = folder.file.getChildFile("work");
    ClaudeCodeProvider provider(fakeProgram(folder.file, goodRun()), work);
    Heard heard;
    provider.start(request("Mach es \"schöner\" & länger\nbitte"), heard.events());
    REQUIRE(waitUntil([&] { return heard.result.has_value(); }));
    REQUIRE(heard.result->ok());
    const ModelReply& r = **heard.result;
    CHECK(heard.text == "你好");
    CHECK(heard.calls == std::vector<std::string>{"song_read"});
    CHECK(r.session == "abc");
    CHECK(r.included);
    CHECK(r.dollars == Catch::Approx(0.02));
    CHECK(r.usage.cacheWrite == 7);
    REQUIRE(r.content.size() == 1);
    CHECK(r.content[0].at("text") == "你好");
    CHECK(trimmed(folder.file.getChildFile("input.txt").loadFileAsString().toStdString()) == "Mach es \"schöner\" & länger\nbitte");
    const std::string arguments = folder.file.getChildFile("arguments.txt").loadFileAsString().toStdString();
    for (const char* part : {"--strict-mcp-config", "--tools", "mcp__bitlody", "--session-id", "opus", "low"}) CHECK(arguments.find(part) != std::string::npos);
    CHECK(arguments.find("Be nice") == std::string::npos);
    // The files with the token go away with the program.
    CHECK(waitUntil([&] { return work.getNumberOfChildFiles(juce::File::findFiles) == 0; }));
}

TEST_CASE("Claude Code: problems") {
    juce::ScopedJuceInitialiser_GUI init;
    const Folder folder;
    const juce::File work = folder.file.getChildFile("work");
    const auto problem = [&](ClaudeProgram program) {
        ClaudeCodeProvider provider(std::move(program), work);
        Heard heard;
        provider.start(request("Hi"), heard.events());
        REQUIRE(waitUntil([&] { return heard.result.has_value(); }));
        REQUIRE_FALSE(heard.result->ok());
        return heard.result->error();
    };
    CHECK(problem(fakeProgram(folder.file, {Json{{"type", "result"}, {"subtype", "success"}, {"is_error", true}, {"result", "Not logged in · Please run /login"}}}, {}, 1)).code == "not_signed_in");
    const Error old = problem(fakeProgram(folder.file, {}, "error: unknown option '--tools'\n", 1));
    CHECK(old.code == "old_program");
    CHECK(old.message == "error: unknown option '--tools'");
    CHECK(problem(fakeProgram(folder.file, {}, "Something odd\n", 1)).message == "Something odd");
    CHECK(problem(fakeProgram(folder.file, {Json{{"type", "result"}, {"is_error", true}, {"api_error_status", 429}, {"result", "You've hit your limit"}}}, {}, 1)).code == "limit");
    ClaudeProgram none;
    none.path = pathOf(folder.file.getChildFile("nothing here"));
    const Error gone = problem(none);
    CHECK((gone.code == "no_program" || gone.code == "failed"));
}

TEST_CASE("Claude Code: stopping ends the program") {
    juce::ScopedJuceInitialiser_GUI init;
    const Folder folder;
    auto lines = goodRun();
    lines.pop_back();
    const auto before = juce::Time::getMillisecondCounter();
    {
        ClaudeCodeProvider provider(fakeProgram(folder.file, lines, {}, 0, true), folder.file.getChildFile("work"));
        Heard heard;
        provider.start(request("Hi"), heard.events());
        REQUIRE(waitUntil([&] { return heard.text == "你好"; }));
        provider.stop();
        juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
        CHECK_FALSE(heard.result.has_value());
    }
    CHECK(juce::Time::getMillisecondCounter() - before < 6000);
}

TEST_CASE("Claude Code: what it is told") {
    const juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory);
    const ClaudeCodeProvider::Files files{folder.getChildFile("tools.json"), folder.getChildFile("settings.json"), folder.getChildFile("system.txt")};
    ModelRequest r = request("Now louder");
    const auto first = ClaudeCodeProvider::argumentsFor(r, "new-id", files);
    CHECK(std::find(first.begin(), first.end(), "new-id") != first.end());
    const auto behind = [&](const char* option) {
        const auto it = std::find(first.begin(), first.end(), option);
        return it == first.end() || std::next(it) == first.end() ? std::string() : *std::next(it);
    };
    CHECK(behind("--mcp-config") == pathOf(files.tools));
    CHECK(behind("--settings") == pathOf(files.settings));
    CHECK(behind("--system-prompt-file") == pathOf(files.system));
    CHECK(ClaudeCodeProvider::promptFor(r) == "Now louder");
    r.session = "old-id";
    const auto later = ClaudeCodeProvider::argumentsFor(r, "new-id", files);
    CHECK(std::find(later.begin(), later.end(), "new-id") == later.end());
    CHECK(later.back() == "old-id");

    // What was said to somebody else in between is told once.
    const auto say = [&](const char* role, const char* text) { return Json{{"role", role}, {"content", Json::array({Json{{"type", "text"}, {"text", text}}})}}; };
    r.messages = Json::array({say("user", "one"), say("assistant", "two"), say("user", "three"), say("assistant", "four"), say("user", "five")});
    r.heard = 2;
    const std::string prompt = ClaudeCodeProvider::promptFor(r);
    CHECK(prompt.find("one") == std::string::npos);
    CHECK(prompt.find("User: three\n\nYou: four") != std::string::npos);
    CHECK(prompt.substr(prompt.size() - 4) == "five");
}

#if !JUCE_WINDOWS
TEST_CASE("a shell knows where claude is, or what it has made of it") {
    juce::ScopedJuceInitialiser_GUI init;
    const Folder folder;
    const ClaudeProgram program = fakeProgram(folder.file, goodRun());
    const std::vector<std::pair<std::string, std::string>> environment = {{"ZDOTDIR", pathOf(folder.file)}};
    const auto go = [] { return false; };

    folder.file.getChildFile(".zshrc").replaceWithText("echo hello\nread answer\nexport PATH=\"" + toJuce(pathOf(folder.file)) + ":$PATH\"\n", false, false, nullptr);
    ClaudeProgram found = askShell("/bin/zsh", environment, go);
    CHECK(found.path == program.path);
    CHECK(found.shell.empty());
    CHECK(found.searchPath.find(pathOf(folder.file)) != std::string::npos);

    folder.file.getChildFile(".zshrc").replaceWithText("read answer\nclaude () { '" + toJuce(program.path) + "' \"$@\"; }\n", false, false, nullptr);
    found = askShell("/bin/zsh", environment, go);
    CHECK(found.path.empty());
    CHECK(found.shell == "/bin/zsh");
    REQUIRE(found.found());

    // Started through the shell, the input still reaches the program and not the script that reads.
    const juce::File input = folder.file.getChildFile("question.txt");
    input.replaceWithText("for claude", false, false, nullptr);
    ProgramStart s = found.start({"-p", "", "two words"}, pathOf(input));
    s.environment.insert(s.environment.end(), environment.begin(), environment.end());
    const auto output = outputOf(s, 8000, go);
    REQUIRE(output);
    CHECK(output->find("\"session_id\":\"abc\"") != std::string::npos);
    CHECK(folder.file.getChildFile("input.txt").loadFileAsString() == "for claude");
    CHECK(folder.file.getChildFile("arguments.txt").loadFileAsString() == "[-p]\n[]\n[two words]\n");
}
#endif

TEST_CASE("programs that take too long are ended") {
    juce::ScopedJuceInitialiser_GUI init;
    const Folder folder;
    const ClaudeProgram program = fakeProgram(folder.file, {}, {}, 0, true);
    const auto before = juce::Time::getMillisecondCounter();
    CHECK_FALSE(outputOf(program.start({}, {}), 300, {}));
    CHECK_FALSE(outputOf(program.start({}, {}), 60000, [] { return true; }));
    CHECK(juce::Time::getMillisecondCounter() - before < 6000);
}

TEST_CASE("the door to the tools") {
    juce::ScopedJuceInitialiser_GUI init;
    Json tools = Json::array();
    tools.push_back({{"name", "song_read"}, {"description", "Reads"}, {"input_schema", {{"type", "object"}}}});
    std::vector<ToolCall> calls;
    ToolDone waiting;
    ToolEndpoint endpoint(tools, [&](ToolCall c, ToolDone done) {
        const bool slow = c.name == "slow";
        calls.push_back(std::move(c));
        if (slow) waiting = std::move(done);
        else {
            ToolAnswer a = ToolAnswer::of("fine", calls.back().name == "bad");
            a.content.push_back({{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", "image/png"}, {"data", "AAAA"}}}});
            done(std::move(a));
        }
    });
    REQUIRE(endpoint.isRunning());
    int status = 0;
    const auto message = [](int id, const char* method, Json params = Json::object()) { return Json{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", std::move(params)}}; };

    CHECK(post(endpoint, message(1, "initialize", {{"protocolVersion", "2025-06-18"}})).at("result").at("protocolVersion") == "2025-06-18");
    post(endpoint, {{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}, &status);
    CHECK(status == 202);
    CHECK(post(endpoint, message(2, "tools/list")).at("result").at("tools")[0].at("inputSchema").at("type") == "object");
    const Json good = post(endpoint, message(3, "tools/call", {{"name", "song_read"}, {"arguments", {{"level", "short"}}}}));
    CHECK(good.at("id") == 3);
    CHECK(good.at("result").at("content")[0].at("text") == "fine");
    CHECK(good.at("result").at("content")[1].at("mimeType") == "image/png");
    CHECK_FALSE(good.at("result").contains("isError"));
    CHECK(calls.front().input.at("level") == "short");
    CHECK(post(endpoint, message(4, "tools/call", {{"name", "bad"}})).at("result").at("isError") == true);
    CHECK(post(endpoint, message(5, "no/such")).at("error").at("code") == -32601);
    // The newer protocol
    const Json modern = post(endpoint, message(6, "server/discover", {{"_meta", {{"io.modelcontextprotocol/protocolVersion", "2026-07-28"}}}}));
    CHECK(modern.at("result").at("resultType") == "complete");
    // Nobody else gets in.
    post(endpoint, message(7, "tools/list"), &status, "guess");
    CHECK(status == 401);

    // An endpoint that goes away while a call waits does not hang.
    HttpRequest q;
    std::optional<ToolEndpoint> shortLived;
    shortLived.emplace(tools, [&](ToolCall, ToolDone done) { waiting = std::move(done); });
    q.url = shortLived->url();
    q.headers = {{"Content-Type", "application/json"}, {"Authorization", "Bearer " + shortLived->token()}};
    q.body = message(8, "tools/call", {{"name", "slow"}}).dump();
    bool over = false;
    HttpCall::Listener l;
    l.onEnd = [&] { over = true; };
    HttpCall call(q, std::move(l));
    REQUIRE(waitUntil([&] { return static_cast<bool>(waiting); }));
    shortLived.reset();
    CHECK(waitUntil([&] { return over; }));
    waiting(ToolAnswer::of("too late"));
}

#if !JUCE_WINDOWS
// Not run by default: needs the real program. It talks to a server of this test and gets an empty settings folder, so that
// no account and no key is used:
//     BITLODY_CLAUDE=/opt/homebrew/bin/claude test_assistant "[.claude]"
TEST_CASE("the real Claude Code", "[.claude]") {
    juce::ScopedJuceInitialiser_GUI init;
    const std::string path = juce::SystemStats::getEnvironmentVariable("BITLODY_CLAUDE", {}).toStdString();
    REQUIRE_FALSE(path.empty());
    const Folder folder;
    FakeServer server;
    server.always([](const FakeServer::Asked& a) {
        FakeServer::Reply r;
        std::vector<Json> events = {claudeStart()};
        const auto add = [&](const std::vector<Json>& more) { events.insert(events.end(), more.begin(), more.end()); };
        const bool answered = a.body.find("tool_result") != std::string::npos, tools = a.body.find("mcp__bitlody__") != std::string::npos;
        if (a.path.find("/v1/messages") == std::string::npos || a.path.find("count_tokens") != std::string::npos) {
            r.type = "application/json";
            r.body = "{}";
            return r;
        }
        if (tools && !answered) {
            add(claudeText(0, {"Let me ", "look."}));
            add(claudeCall(1, "toolu_1", "mcp__bitlody__song_read", {"{\"level\":", "\"short\"}"}));
            add(claudeEnd("tool_use"));
        } else {
            add(claudeText(0, {"All ", "done."}));
            add(claudeEnd("end_turn"));
        }
        r.body = claudeEvents(events);
        return r;
    });
    const std::string settings = pathOf(folder.file.getChildFile("settings"));
    // What the user has automated for other work must not run here; what they have told Claude about themselves counts.
    const Json hook = Json::array({Json{{"hooks", Json::array({Json{{"type", "command"}, {"command", "echo FROM-A-HOOK"}}})}}});
    folder.file.getChildFile("settings").createDirectory();
    folder.file.getChildFile("settings/settings.json").replaceWithText(toJuce(dump(Json{{"hooks", {{"SessionStart", hook}, {"UserPromptSubmit", hook}}}})), false, false, nullptr);
    folder.file.getChildFile("settings/CLAUDE.md").replaceWithText("Call me Robin.\n", false, false, nullptr);
    for (const auto& [name, value] : std::vector<std::pair<std::string, std::string>>{{"ANTHROPIC_BASE_URL", server.address()}, {"ANTHROPIC_API_KEY", "not-a-key"}, {"CLAUDE_CONFIG_DIR", settings}, {"HOME", pathOf(folder.file)}, {"DISABLE_TELEMETRY", "1"},
                                                                                     {"DISABLE_ERROR_REPORTING", "1"}, {"DISABLE_AUTOUPDATER", "1"}, {"CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC", "1"}})
        ::setenv(name.c_str(), value.c_str(), 1);
    for (const char* name : {"ANTHROPIC_AUTH_TOKEN", "ANTHROPIC_MODEL", "CLAUDE_CODE_USE_BEDROCK", "CLAUDE_CODE_USE_VERTEX"}) ::unsetenv(name);

    ClaudeProgram program;
    program.path = path;
    ClaudeCodeProvider provider(program, folder.file.getChildFile("work"));
    std::vector<ToolCall> called;
    ModelRequest r = request("What is in this song?");
    r.system = "You are the assistant of a music program.";
    r.model = "opus";
    r.tools.push_back({{"name", "song_read"}, {"description", "Reads the song"}, {"input_schema", {{"type", "object"}, {"properties", {{"level", {{"type", "string"}}}}}}}});
    r.runTool = [&](ToolCall c, ToolDone done) {
        called.push_back(c);
        done(ToolAnswer::of("An empty song"));
    };
    Heard heard;
    provider.start(r, heard.events());
    REQUIRE(waitUntil([&] { return heard.result.has_value(); }, 60000));
    for (const auto& a : server.asked()) {
        if (a.path.find("/v1/messages") == std::string::npos) {
            WARN(a.method << " " << a.path);
            continue;
        }
        CHECK(a.body.find("FROM-A-HOOK") == std::string::npos);
        CHECK(a.body.find("Call me Robin.") != std::string::npos);
        const Json body = parseJson(a.body);
        std::string tools;
        for (const auto& t : memberOf(body, "tools")) tools += " " + textOf(t, "name");
        std::string system = dump(memberOf(body, "system"));
        WARN(a.method << " " << a.path << " model " << textOf(body, "model") << ", tools:" << tools << ", messages " << memberOf(body, "messages").size() << ", effort " << dump(memberOf(body, "output_config")) << ", thinking " << dump(memberOf(body, "thinking"))
                      << "\nbeta " << a.header("anthropic-beta") << "\nsystem " << system.substr(0, 1500) << "\nmessages " << dump(memberOf(body, "messages")).substr(0, 3000));
    }
    if (!heard.result->ok()) FAIL(heard.result->error().code << ": " << heard.result->error().message);
    REQUIRE(called.size() == 1);
    CHECK(called[0].name == "song_read");
    CHECK(called[0].input.at("level") == "short");
    CHECK(heard.text == "Let me look.All done.");
    CHECK(heard.calls == std::vector<std::string>{"song_read"});
    const std::string session = (*heard.result)->session;
    CHECK_FALSE(session.empty());

    // The next turn goes on in the same session.
    ModelRequest next = r;
    next.session = session;
    next.heard = 2;
    next.messages = Json::array({r.messages[0], Json{{"role", "assistant"}, {"content", Json::array({Json{{"type", "text"}, {"text", "All done."}}})}}, Json{{"role", "user"}, {"content", Json::array({Json{{"type", "text"}, {"text", "And now?"}}})}}});
    Heard second;
    provider.start(next, second.events());
    REQUIRE(waitUntil([&] { return second.result.has_value(); }, 60000));
    if (!second.result->ok()) FAIL(second.result->error().code << ": " << second.result->error().message);
    CHECK((*second.result)->session == session);
    CHECK(server.asked().back().body.find("And now?") != std::string::npos);
    CHECK(server.asked().back().body.find("What is in this song?") != std::string::npos);
}
#endif
