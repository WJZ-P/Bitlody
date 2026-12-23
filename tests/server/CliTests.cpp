// bitlody-cli as other programs see it: a child process with real pipes, talking to a server in this
// process, or to this program itself in the role of the desktop app.
#include "Child.h"
#include "Support.h"

#include "api/server/Discovery.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::test;

namespace {

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
std::string pathOf(const juce::File& f) { return f.getFullPathName().toStdString(); }
juce::File thisProgram() { return juce::File::getSpecialLocation(juce::File::currentExecutableFile); }

// It is built next to the folder of the tests. Not every build has it.
juce::File cli() {
    if (const auto given = juce::SystemStats::getEnvironmentVariable("BITLODY_CLI", {}); given.isNotEmpty()) return juce::File(given);
    const auto folder = thisProgram().getParentDirectory();
    for (const auto& name : {juce::String("bitlody-cli"), juce::String("bitlody-cli.exe")})
        for (const auto& place : {folder.getSiblingFile(name), folder.getParentDirectory().getParentDirectory().getChildFile(folder.getFileName()).getChildFile(name), folder.getChildFile(name)})
            if (place.existsAsFile()) return place;
    return {};
}
#define NEEDS_CLI() if (cli() == juce::File()) SKIP("bitlody-cli has not been built")

// A settings folder and what bitlody-cli has to know about it.
struct Place {
    TempFolder temp;
    std::map<std::string, std::string> environment;
    Place() {
        temp.folder.getChildFile("settings.json").replaceWithText("{\"ui.language\": \"en\"}");
        environment = {{"BITLODY_SETTINGS_DIR", pathOf(temp.folder)}, {"BITLODY_PORT", ""}, {"BITLODY_APP", pathOf(thisProgram())}, {"BITLODY_APP_ARGS", "[app]"}};
    }
    AppOptions options() const {
        AppOptions o;
        o.settingsDir = temp.folder;
        return o;
    }
    std::unique_ptr<App> app() const {
        auto a = std::make_unique<App>(options());
        const auto file = server::discoveryFile(temp.folder, a->port());
        REQUIRE(pumpUntil([&] { return file.existsAsFile() && temp.folder.getChildFile("mcp-cache.json").existsAsFile(); }));
        return a;
    }
    int starts() const { return temp.folder.getChildFile("starts").loadFileAsString().length(); }
    // Closes what was started in the role of the app.
    void closeApps() const {
        temp.folder.getChildFile("quit").replaceWithText("now");
        CHECK(pumpUntil([&] { return server::readDiscoveries(temp.folder).empty(); }, 15000));
    }
};

struct Ran {
    int code = -1;
    std::string out, err;
};
Ran run(const Place& place, const std::vector<std::string>& arguments, const std::string& input = {}, int milliseconds = 30000) {
    Child child(pathOf(cli()), arguments, place.environment);
    REQUIRE(child.started());
    child.write(input);
    child.closeInput();
    REQUIRE(pumpUntil([&] { return child.exitCode().has_value(); }, milliseconds));
    return {*child.exitCode(), child.output(), child.errors()};
}

// An app that dies at the worst moment: it says who it is, and hangs up on everything else without reading it.
class DyingApp {
public:
    explicit DyingApp(const Place& place) {
        REQUIRE(listener_.createListener(0, "127.0.0.1"));
        server::Discovery d;
        d.port = listener_.getBoundPort();
        d.token = "t";
        d.instance = "dying";
        REQUIRE(server::writePrivateFile(server::discoveryFile(place.temp.folder, d.port), d.toJson().dump()));
        thread_ = std::thread([this] {
            while (!leaving_) {
                if (listener_.waitUntilReady(true, 50) != 1) continue;
                const std::unique_ptr<juce::StreamingSocket> caller(listener_.waitForNextConnection());
                char start[4] = {};
                if (!caller || caller->read(start, 3, true) != 3 || std::string(start) != "GET") continue;
                static const std::string kAnswer = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 20\r\nConnection: close\r\n\r\n{\"instance\":\"dying\"}";
                caller->write(kAnswer.data(), static_cast<int>(kAnswer.size()));
                char rest[4096];
                while (caller->waitUntilReady(true, 1000) == 1 && caller->read(rest, sizeof(rest), false) > 0) {}
            }
        });
    }
    ~DyingApp() {
        leaving_ = true;
        thread_.join();
    }

private:
    juce::StreamingSocket listener_;
    std::atomic<bool> leaving_{false};
    std::thread thread_;
};

// `bitlody-cli mcp` with a client in front of it.
class Client {
public:
    explicit Client(const Place& place, std::vector<std::string> more = {}) : child_(pathOf(cli()), arguments(std::move(more)), place.environment) { REQUIRE(child_.started()); }

    void send(const std::string& line) { REQUIRE(child_.write(line + "\n")); }
    Json ask(const std::string& line, int milliseconds = 30000) {
        const Json id = Json::parse(line)["id"];
        send(line);
        return answer(id, milliseconds);
    }
    Json answer(const Json& id, int milliseconds = 30000) {
        Json found;
        REQUIRE(pumpUntil([&] {
            for (auto& line : lines())
                if (line.contains("id") && line["id"] == id) found = std::move(line);
            return !found.is_null();
        }, milliseconds));
        return found;
    }
    std::vector<Json> lines() const {
        std::vector<Json> out;
        const std::string text = child_.output();
        for (std::size_t at = 0, end; (end = text.find('\n', at)) != std::string::npos; at = end + 1) {
            out.push_back(Json::parse(text.substr(at, end - at), nullptr, false));
            CHECK(out.back().is_object());      // nothing else may appear there
        }
        return out;
    }
    std::string initialize(const std::string& name = "claude-code") {
        const Json hello = ask(R"({"jsonrpc":"2.0","id":"init","method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":")" + name + R"(","version":"2.1"}}})");
        send(R"({"jsonrpc":"2.0","method":"notifications/initialized"})");
        return hello["result"]["instructions"];
    }
    std::string call(int id, const std::string& tool, const Json& arguments = Json::object()) {
        return textOf(ask(Json{{"jsonrpc", "2.0"}, {"id", id}, {"method", "tools/call"}, {"params", {{"name", tool}, {"arguments", arguments}}}}.dump())["result"]);
    }
    Child& child() { return child_; }

private:
    static std::vector<std::string> arguments(std::vector<std::string> more) {
        more.insert(more.begin(), "mcp");
        return more;
    }
    Child child_;
};

}  // namespace

// Not a test: this program as the desktop app, started by bitlody-cli. The folder shows how often.
TEST_CASE("The role of the app", "[.app]") {
    const juce::File folder(juce::SystemStats::getEnvironmentVariable("BITLODY_SETTINGS_DIR", {}));
    if (!folder.getChildFile("settings.json").existsAsFile()) return;
    folder.getChildFile("starts").appendText("x");
    AppOptions options;
    options.settingsDir = folder;
    App app(options);
    pumpUntil([&] { return !folder.isDirectory() || folder.getChildFile("quit").existsAsFile(); }, 60000);
}

// ------------------------------------------------------------------------------------------ the bridge
TEST_CASE("Bridge: a client of the older generation", "[cli][bridge]") {
    NEEDS_CLI();
    const Place place;
    const auto app = place.app();
    Client client(place);
    CHECK(client.initialize().size() > 300);
    CHECK(client.call(1, "track_add", {{"name", "Bass"}}).rfind("Added track", 0) == 0);
    CHECK(app->song().history().back().actor.name == "Claude Code");
    CHECK(client.ask(R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})")["result"]["tools"] == app->modern("tools/list").json()["result"]["tools"]);
    // Errors keep their id, or the client would wait forever
    CHECK(client.ask(R"({"jsonrpc":"2.0","id":3,"method":"nope"})")["error"]["code"] == -32601);
    CHECK(client.ask(R"({"jsonrpc":"2.0","id":4,"method":"tools/list","params":[1]})")["error"]["code"] == -32600);
    // Progress comes in between
    client.send(R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"slow","arguments":{"ms":900},"_meta":{"progressToken":"p"}}})");
    CHECK(textOf(client.answer(5)["result"]) == R"({"steps":45})");
    int progress = 0;
    for (const auto& line : client.lines()) progress += line.contains("method") && line["method"] == "notifications/progress" && line["params"]["progressToken"] == "p" ? 1 : 0;
    CHECK(progress >= 2);
    // Rubbish does not stop it, and Windows line ends are welcome
    client.send("rubbish");
    client.send("");
    client.send("[]");
    client.send(R"({"jsonrpc":"2.0","id":99,"result":{}})");
    CHECK(client.child().write("{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"ping\"}\r\n"));
    CHECK(client.answer(6)["result"].empty());
    CHECK(contains(client.child().errors(), "not JSON"));
    // Several messages in one list
    client.send(R"([{"jsonrpc":"2.0","id":7,"method":"ping"},{"jsonrpc":"2.0","id":8,"method":"ping"}])");
    client.answer(7);
    client.answer(8);
    CHECK(app->server().clients().size() == 1);
    const auto start = juce::Time::getMillisecondCounter();
    client.child().closeInput();
    REQUIRE(pumpUntil([&] { return client.child().exitCode().has_value(); }, 3000));
    CHECK(client.child().exitCode() == 0);
    CHECK(juce::Time::getMillisecondCounter() - start < 300);       // Claude Code does not wait longer
    CHECK(app->server().clients().empty());             // it has said goodbye
}

TEST_CASE("Bridge: a client of the newer generation", "[cli][bridge]") {
    NEEDS_CLI();
    const Place place;
    const auto app = place.app();
    Client client(place);
    const std::string meta = Json(modernMeta("codex-mcp-client")).dump();
    const Json found = client.ask(R"({"jsonrpc":"2.0","id":1,"method":"server/discover","params":{"_meta":)" + meta + "}}")["result"];
    CHECK(found["supportedVersions"][0] == kVersion);
    const Json added = client.ask(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"track_add","arguments":{"name":"贝斯"},"_meta":)" + meta + "}}")["result"];
    CHECK(added["resultType"] == "complete");
    CHECK(app->trackNames() == std::vector<std::string>{"贝斯"});
    CHECK(app->song().history().back().actor.name == "Codex");
    // A name that does not fit into a header travels all the same
    const Json unknown = client.ask(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"添加轨道","arguments":{},"_meta":)" + meta + "}}");
    CHECK(unknown["error"]["code"] == -32602);
    CHECK(contains(unknown["error"]["message"], "添加轨道"));
    CHECK(client.ask(R"({"jsonrpc":"2.0","id":4,"method":"resources/read","params":{"uri":"bitlody://song","_meta":)" + meta + "}}")["result"].contains("contents"));
}

TEST_CASE("Bridge: cancelling", "[cli][bridge]") {
    NEEDS_CLI();
    const Place place;
    const auto app = place.app();
    Client client(place);
    const bool modern = GENERATE(false, true);
    if (!modern) client.initialize();
    const std::string meta = modern ? R"(,"_meta":)" + Json(modernMeta()).dump() : "";
    client.send(R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"slow","arguments":{"ms":20000})" + meta + "}}");
    REQUIRE(pumpUntil([&] { return app->running == 1; }));
    client.send(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":77}})");
    pump(300);
    CHECK(app->running == 1);
    client.send(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":4}})");
    REQUIRE(pumpUntil([&] { return app->cancelled == 1; }, 3000));
    CHECK(client.ask(R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"song_read","arguments":{})" + meta + "}}").contains("result"));
    for (const auto& line : client.lines()) CHECK_FALSE((line.contains("id") && line["id"] == 4));      // no answer after that
}

TEST_CASE("Bridge: the app is closed and opened again", "[cli][bridge]") {
    NEEDS_CLI();
    const Place place;
    auto app = place.app();
    const Json tools = app->modern("tools/list").json()["result"]["tools"];
    Client client(place, {"--no-launch"});
    client.initialize();
    CHECK(client.call(1, "track_add", {{"name", "Bass"}}).rfind("Added track", 0) == 0);
    // Closed while a call is running
    client.send(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"slow","arguments":{"ms":20000}}})");
    REQUIRE(pumpUntil([&] { return app->running == 1; }));
    pump(400);
    app.reset();
    const Json lost = client.answer(2)["result"];
    CHECK(lost["isError"] == true);
    CHECK((contains(textOf(lost), "closing") || contains(textOf(lost), "may or may not have happened")));
    // While it is closed the client still sees the tools, and is told what to do
    const Json closed = client.ask(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"song_read","arguments":{}}})")["result"];
    CHECK(closed["isError"] == true);
    CHECK(textOf(closed) == "Bitlody is not running. Start it and try again.");
    CHECK(client.ask(R"({"jsonrpc":"2.0","id":4,"method":"tools/list"})")["result"]["tools"] == tools);
    CHECK(client.ask(R"({"jsonrpc":"2.0","id":5,"method":"ping"})").contains("result"));
    CHECK(client.ask(R"({"jsonrpc":"2.0","id":6,"method":"prompts/get","params":{"name":"compose"}})")["error"]["code"] == -32000);
    // Another start has another port
    app = place.app();
    CHECK(client.call(7, "track_add", {{"name", "Lead"}}).rfind("Added track", 0) == 0);
    CHECK(app->song().history().back().actor.name == "Claude Code");
    CHECK(place.starts() == 0);
}

TEST_CASE("Bridge: a crash leaves its file behind", "[cli][bridge]") {
    NEEDS_CLI();
    const Place place;
    server::Discovery dead;
    dead.port = 1;
    dead.token = "x";
    dead.instance = "gone";
    REQUIRE(server::writePrivateFile(server::discoveryFile(place.temp.folder, 8737), Json(dead.toJson()).dump()));
    Client client(place, {"--no-launch"});
    const std::string instructions = client.initialize();
    CHECK(contains(instructions, "opens it"));          // nothing is known yet, but the client gets its answer
    CHECK(client.ask(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})")["error"]["code"] == -32000);
    CHECK(client.ask(Json{{"jsonrpc", "2.0"}, {"id", 2}, {"method", "server/discover"}, {"params", {{"_meta", modernMeta()}}}}.dump())["result"]["supportedVersions"][0] == kVersion);
}

TEST_CASE("Bridge: the first call opens the app, once", "[cli][bridge]") {
    NEEDS_CLI();
    const Place place;
    place.app();                // has run before, so the tools are known
    Client one(place), two(place);
    one.initialize();
    two.initialize("codex-mcp-client");
    CHECK(one.ask(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})")["result"]["tools"].size() > 5);
    CHECK(place.starts() == 0);
    const std::string call = R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"track_add","arguments":{"name":"Bass"}}})";
    one.send(call);
    two.send(call);
    CHECK(textOf(one.answer(2)["result"]).rfind("Added track", 0) == 0);
    CHECK(textOf(two.answer(2)["result"]).rfind("Added track", 0) == 0);
    CHECK(place.starts() == 1);
    CHECK(contains(two.call(3, "history"), "Claude Code"));                 // both work on the same song
    // The app lives on when the clients have gone
    one.child().closeInput();
    two.child().closeInput();
    REQUIRE(pumpUntil([&] { return one.child().exitCode() && two.child().exitCode(); }, 3000));
    CHECK(contains(run(place, {"status"}).out, "Bitlody " BITLODY_VERSION));
    place.closeApps();
}

TEST_CASE("Bridge: before the very first start the list of tools opens the app", "[cli][bridge]") {
    NEEDS_CLI();
    const Place place;
    Client client(place);
    client.initialize();
    pump(300);
    CHECK(place.starts() == 0);         // many clients only say hello
    CHECK(client.ask(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})")["result"]["tools"].size() > 5);
    CHECK(place.starts() == 1);
    place.closeApps();
}

TEST_CASE("Bridge: requests from a pipe are answered before it ends", "[cli][bridge]") {
    NEEDS_CLI();
    const Place place;
    const auto app = place.app();
    std::string input;
    for (int i = 0; i < 40; ++i) input += Json{{"jsonrpc", "2.0"}, {"id", i}, {"method", "tools/call"}, {"params", {{"name", "track_add"}, {"arguments", {{"name", "T" + std::to_string(i)}}}}}}.dump() + "\n";
    const auto r = run(place, {"mcp"}, input);
    CHECK(r.code == 0);
    CHECK(std::count(r.out.begin(), r.out.end(), '\n') == 40);
    CHECK(app->trackNames().size() == 40);
    // Large answers arrive in one piece
    const auto big = run(place, {"mcp"}, R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"big","arguments":{"chars":30000}}})" "\n");
    CHECK(textOf(Json::parse(big.out)["result"]).size() >= 30000);
}

// ---------------------------------------------------------------------------------------- the commands
TEST_CASE("Cli: call", "[cli]") {
    NEEDS_CLI();
    const Place place;
    const auto app = place.app();
    const auto added = run(place, {"call", "track_add", "--name", "808", "--volume", "9"});
    INFO(added.out << added.err);
    CHECK(added.code == 0);
    CHECK(added.out.rfind("Added track t", 0) == 0);
    CHECK(added.out.back() == '\n');
    CHECK(added.err == "! this is loud\n");
    CHECK(app->trackNames() == std::vector<std::string>{"808"});
    CHECK(app->song().project().tracks[0]->volumeDb == 9.0);
    CHECK(app->song().history().back().actor.name == "Command line");

    // The other ways to give parameters
    CHECK(run(place, {"call", "track_add", R"({"name":"JSON \"贝斯\""})"}).code == 0);
    CHECK(run(place, {"call", "track_add", "-"}, R"({"name":"stdin"})").code == 0);
    const auto file = place.temp.folder.getChildFile("params.json");
    REQUIRE(file.replaceWithText("{\"name\":\"file\"}"));
    CHECK(run(place, {"call", "track_add", "--file", pathOf(file)}).code == 0);
    CHECK(run(place, {"call", "track_add", "--name=--dashes and 吉他"}).code == 0);
    CHECK(app->trackNames() == std::vector<std::string>{"808", "JSON \"贝斯\"", "stdin", "file", "--dashes and 吉他"});
    CHECK(run(place, {"call", "settings_set", "--key", "ui.zoom", "--value", "1.5"}).code == 0);
    CHECK(app->session().settings().all()["ui.zoom"].dump() == "1.5");          // a number, because the parameter takes anything
    CHECK(run(place, {"call", "slow", "--ms", "40", "--fail"}).code == 1);

    const auto data = run(place, {"call", "track_volume", "--track", app->song().project().tracks[0]->id.str(), "--db", "-3"});
    CHECK(data.out == "ok\n");
    CHECK(app->song().project().tracks[0]->volumeDb == -3.0);
    const auto json = run(place, {"call", "--json", "song_read"});
    CHECK(Json::parse(json.out)["text"].get<std::string>().find("808") != std::string::npos);
}

TEST_CASE("Cli: what goes wrong, and the exit codes", "[cli]") {
    NEEDS_CLI();
    const Place place;
    {
        const auto app = place.app();
        const auto unknown = run(place, {"call", "track_ad"});
        CHECK(unknown.code == 1);
        CHECK(unknown.out.empty());
        CHECK(contains(unknown.err, "track_add"));
        const auto missing = run(place, {"call", "track_add"});
        CHECK(missing.code == 1);
        CHECK(contains(missing.err, "missing parameter"));
        CHECK(Json::parse(run(place, {"call", "--json", "track_add"}).out)["error"]["code"] == "invalid_params");
        CHECK(run(place, {"call", "track_add", "Bass"}).code == 2);
        CHECK(run(place, {"call", "track_add", "{name:Bass}"}).code == 2);
        CHECK(run(place, {"call", "track_add", "{\"name\":", "\"Bass\"}"}).code == 2);
        CHECK(run(place, {"call", "track_add", "-"}, "[]").code == 2);
        CHECK(run(place, {"call", "track_add", "--file", "no.json"}).code == 2);
        CHECK(run(place, {"call"}).code == 2);
        CHECK(app->song().history().empty());
        CHECK(run(place, {"--port", "1", "--no-launch", "call", "song_read"}).code == 3);
    }
    CHECK(run(place, {"fly"}).code == 2);
    CHECK(run(place, {"--port", "x", "status"}).code == 2);
    CHECK(run(place, {"--port"}).code == 2);
    CHECK(run(place, {"mcp", "more"}).code == 2);
    CHECK(run(place, {}).code == 2);
    const auto help = run(place, {"--help"});
    CHECK(help.code == 0);
    CHECK(contains(help.out, "bitlody-cli call <command>"));
    CHECK(run(place, {"--version"}).out == "bitlody-cli " BITLODY_VERSION "\n");

    const auto closed = run(place, {"call", "--no-launch", "song_read"});
    CHECK(closed.code == 3);
    CHECK(contains(closed.err, "Bitlody is not running."));
    CHECK(run(place, {"status"}).code == 3);
    CHECK(run(place, {"events"}).code == 3);
    CHECK(place.starts() == 0);
}

TEST_CASE("Cli: a connection that the user has switched off stays off", "[cli]") {
    NEEDS_CLI();
    const Place place;
    REQUIRE(place.temp.folder.getChildFile("settings.json").replaceWithText("{\"ui.language\": \"en\", \"server.enabled\": false}"));
    const auto r = run(place, {"call", "song_read"});
    CHECK(r.code == 3);
    CHECK(contains(r.err, "switched off"));
    CHECK(place.starts() == 0);                              // and nobody starts a second Bitlody only to wait for it
}

TEST_CASE("Cli: the app dies while it is being talked to", "[cli]") {
    NEEDS_CLI();
    const Place place;
    const DyingApp app(place);
    // Large enough to be still on its way when the connection breaks
    const auto file = place.temp.folder.getChildFile("long.json");
    REQUIRE(file.replaceWithText("{\"name\": \"" + juce::String::repeatedString("x", 8000000) + "\"}"));
    const auto r = run(place, {"call", "--no-launch", "track_add", "--file", pathOf(file)});
    CHECK(r.code == 3);
    CHECK(contains(r.err, "may or may not have happened"));

    Client client(place, {"--no-launch"});
    client.send(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"track_add","arguments":{"name":")" + std::string(8000000, 'x') + R"("}}})");
    CHECK(client.answer(1)["result"]["isError"] == true);
    CHECK_FALSE(client.child().exitCode());
}

TEST_CASE("Cli: call opens the app", "[cli]") {
    NEEDS_CLI();
    const Place place;
    CHECK(run(place, {"call", "track_add", "--name", "First"}).code == 0);
    CHECK(place.starts() == 1);
    CHECK(contains(run(place, {"call", "song_read"}).out, "First"));
    CHECK(place.starts() == 1);
    place.closeApps();
}

TEST_CASE("Cli: pictures and progress", "[cli]") {
    NEEDS_CLI();
    const Place place;
    const auto app = place.app();
    const auto file = place.temp.folder.getChildFile("shot.png");
    const auto shown = run(place, {"call", "--save", pathOf(file), "picture"});
    CHECK(shown.code == 0);
    CHECK(shown.out == "a picture\n");
    CHECK(file.getSize() > 50);
    CHECK(contains(run(place, {"call", "picture"}).err, "--save"));
    CHECK(run(place, {"call", "--save", pathOf(place.temp.folder.getChildFile("settings.json/x.png")), "picture"}).code == 1);
    const auto slow = run(place, {"call", "slow", "--ms", "700"});
    CHECK(Json::parse(slow.out)["steps"] == 35);
    CHECK(slow.err.empty());            // progress is only for people who look at a terminal
}

TEST_CASE("Cli: lists and help without the app", "[cli]") {
    NEEDS_CLI();
    const Place place;
    CHECK(run(place, {"list"}).code == 3);
    CHECK(run(place, {"guide"}).code == 3);
    place.app();
    const auto all = run(place, {"list"});
    CHECK(all.code == 0);
    CHECK(contains(all.out, "track_add               Add track\n"));
    CHECK(run(place, {"list", "VOLUME", "track"}).out == "track_volume            Change volume\n");
    CHECK(run(place, {"list", "xyzzy"}).code == 1);
    CHECK(Json::parse(run(place, {"list", "--json"}).out).size() > 20);
    const auto one = run(place, {"describe", "track_volume"});
    CHECK(contains(one.out, "track_volume [edit]"));
    CHECK(contains(one.out, "db (required): Level in dB. number, -96 to 12"));
    CHECK(contains(run(place, {"describe", "volume"}).err, "track_volume"));
    CHECK(run(place, {"guide"}).out.size() > 2000);
    CHECK(place.starts() == 0);

    REQUIRE(place.temp.folder.getChildFile("settings.json").replaceWithText("{\"ui.language\": \"zh\"}"));
    CHECK(contains(run(place, {"list", "track_add"}).out, "添加轨道"));
    CHECK(contains(run(place, {"--help"}).out, "退出码"));
}

TEST_CASE("Cli: events", "[cli]") {
    NEEDS_CLI();
    const Place place;
    auto app = place.app();
    Child child(pathOf(cli()), {"events", "song", "hello"}, place.environment);
    REQUIRE(pumpUntil([&] { return contains(child.output(), "\"event\":\"hello\""); }));
    REQUIRE(app->user("track_add", {{"name", "Bass"}}));
    REQUIRE(pumpUntil([&] { return contains(child.output(), "\"event\":\"song\""); }));
    const std::string out = child.output();
    CHECK(std::count(out.begin(), out.end(), '\n') == 2);
    app.reset();
    REQUIRE(pumpUntil([&] { return child.exitCode().has_value(); }));
    CHECK(child.exitCode() == 0);
}

TEST_CASE("Cli: several apps", "[cli]") {
    NEEDS_CLI();
    const Place place;
    const auto first = place.app(), second = place.app();
    REQUIRE(second->user("track_add", {{"name", "Second"}}));
    const auto status = run(place, {"status"});
    CHECK(contains(status.out, first->server().url()));
    CHECK(contains(status.out, "also running: port " + std::to_string(second->port())));
    CHECK(contains(run(place, {"--port", std::to_string(second->port()), "call", "song_read"}).out, "Second"));
    CHECK_FALSE(contains(run(place, {"call", "song_read"}).out, "Second"));

    // A client stays with the song it has begun with, even when the other app would now come first
    auto third = std::make_unique<Client>(place);
    third->initialize();
    CHECK_FALSE(contains(third->call(1, "song_read"), "Second"));
    first->session().setServer(nullptr);
    CHECK(contains(third->call(2, "song_read"), "Second"));                 // the first one is gone
    first->session().setServer(std::make_shared<ApiServer>(first->session(), 0));
    REQUIRE(pumpUntil([&] { return server::readDiscoveries(place.temp.folder).size() == 2; }));
    CHECK(contains(third->call(3, "song_read"), "Second"));
}

// ------------------------------------------------------------------------------------------------ setup
TEST_CASE("Cli: setup prints", "[cli][setup]") {
    NEEDS_CLI();
    const Place place;
    const auto home = pathOf(place.temp.folder.getChildFile("home"));
    const auto all = run(place, {"setup", "--home", home});
    CHECK(all.code == 0);
    for (const char* client : {"claude", "codex", "gemini", "cursor", "vscode", "claude-desktop"}) {
        CHECK(contains(all.out, std::string("  ") + client + " "));
        const auto one = run(place, {"setup", client, "--home", home});
        CHECK(one.code == 0);
        CHECK(contains(one.out, "bitlody-cli"));
        CHECK(contains(one.out, std::string("bitlody-cli setup ") + client + " --write"));
        CHECK(Json::parse(run(place, {"setup", client, "--home", home, "--json"}).out)["id"] == client);
    }
    CHECK(run(place, {"setup", "emacs"}).code == 2);
    CHECK(run(place, {"setup", "--write"}).code == 2);
    CHECK(run(place, {"setup", "claude", "--force"}).code == 2);
    CHECK_FALSE(juce::File(home).exists());         // looking changes nothing
}

TEST_CASE("Cli: setup changes a JSON file and nothing else in it", "[cli][setup]") {
    NEEDS_CLI();
    const Place place;
    const auto home = place.temp.folder.getChildFile("home");
    const auto write = [&](const char* client) { return run(place, {"setup", client, "--write", "--home", pathOf(home)}); };
    const auto cursor = home.getChildFile(".cursor/mcp.json");
    CHECK(write("cursor").code == 0);               // there was no file
    Json made = Json::parse(cursor.loadFileAsString().toStdString());
    CHECK(made["mcpServers"]["bitlody"]["command"] == pathOf(cli()));
    CHECK(made["mcpServers"]["bitlody"]["args"] == Json::array({"mcp"}));
    CHECK(contains(write("cursor").out, "Already set up"));
    CHECK(cursor.getParentDirectory().getNumberOfChildFiles(juce::File::findFiles) == 1);

    const auto claude = home.getChildFile(".claude.json");
    const juce::String before = juce::String::fromUTF8("{\r\n    \"numStartups\": 12,\r\n    \"mcpServers\": {\r\n        \"other\": {\"url\": \"http://x\"},\r\n        \"bitlody\": {\"command\": \"/old/bitlody-cli\", \"timeout\": 5}\r\n    },\r\n    \"theme\": \"暗\"\r\n}\r\n");
    REQUIRE(claude.replaceWithText(before));
    const auto r = write("claude");
    CHECK(r.code == 0);
    const std::string text = claude.loadFileAsString().toStdString();
    const Json now = Json::parse(text);
    CHECK(now["numStartups"] == 12);
    CHECK(now["theme"] == "暗");
    CHECK(now["mcpServers"]["other"]["url"] == "http://x");
    CHECK(now["mcpServers"]["bitlody"]["command"] == pathOf(cli()));
    CHECK(now["mcpServers"]["bitlody"]["timeout"] == 5);                    // what the user has added stays
    CHECK(contains(text, "\r\n    \"numStartups\""));                        // as well as the look of the file
    const auto backups = home.findChildFiles(juce::File::findFiles, false, ".claude.json.before-bitlody-*");
    REQUIRE(backups.size() == 1);
    CHECK(backups[0].loadFileAsString() == before);
    CHECK(contains(r.out, backups[0].getFileName().toStdString()));         // Windows may write the folder in another way

    const auto gemini = home.getChildFile(".gemini/settings.json");
    REQUIRE(gemini.create());
    REQUIRE(gemini.replaceWithText("{\n  // my settings\n  \"theme\": \"x\"\n}\n"));
    const auto refused = write("gemini");
    CHECK(refused.code == 1);
    CHECK(contains(refused.err, "comments"));
    CHECK(contains(refused.err, "\"mcpServers\""));                         // and how to do it by hand
    CHECK(contains(gemini.loadFileAsString().toStdString(), "// my settings"));
}

TEST_CASE("Cli: setup changes a TOML file and nothing else in it", "[cli][setup]") {
    NEEDS_CLI();
    const Place place;
    const auto home = place.temp.folder.getChildFile("home");
    const auto file = home.getChildFile(".codex/config.toml");
    const auto write = [&](const std::string& before) {
        REQUIRE(file.create());
        REQUIRE(file.replaceWithText(juce::String::fromUTF8(before.c_str()), false, false, before.find("\r\n") != std::string::npos ? "\r\n" : "\n"));
        return run(place, {"setup", "codex", "--write", "--home", pathOf(home)});
    };
    const auto text = [&] {
        juce::MemoryBlock bytes;
        file.loadFileAsData(bytes);
        return bytes.toString().toStdString();
    };
    const std::string command = "command = " + Json(pathOf(cli())).dump();
    const std::string table = "[mcp_servers.bitlody]\n" + command + "\nargs = [\"mcp\"]\nstartup_timeout_sec = 30\ntool_timeout_sec = 300\n";

    CHECK(write("").code == 0);
    CHECK(text() == table);
    CHECK(contains(run(place, {"setup", "codex", "--write", "--home", pathOf(home)}).out, "Already set up"));
    const std::string own = "model = \"gpt\"  # mine\n\n[mcp_servers.other]\ncommand = \"x\"\n";
    CHECK(write(own).code == 0);
    CHECK(text() == own + "\n" + table);
    // An old path is replaced, the rest of the table stays
    CHECK(write("[mcp_servers.bitlody]\ncommand = \"/old\"\nargs = [\"mcp\"]\ntool_timeout_sec = 900\nenabled = true\n\n[mcp_servers.bitlody.env]\nA = \"1\"\n").code == 0);
    CHECK(text() == "[mcp_servers.bitlody]\n" + command + "\nargs = [\"mcp\"]\ntool_timeout_sec = 900\nenabled = true\nstartup_timeout_sec = 30\n\n[mcp_servers.bitlody.env]\nA = \"1\"\n");
    // Other ways to write it are left to the user
    for (const char* other : {"[mcp_servers]\nbitlody = { command = \"x\" }\n", "mcp_servers.bitlody.command = \"x\"\n", "[mcp_servers.bitlody]\ncommand = \"/old\"\nargs = [\n  \"mcp\",\n]\n"}) {
        INFO(other);
        const auto r = write(other);
        CHECK(r.code == 1);
        CHECK(text() == other);
        CHECK(contains(r.err, "[mcp_servers.bitlody]"));
    }
    CHECK(write("a = 1\r\n").code == 0);
    CHECK(text().rfind("a = 1\r\n\r\n[mcp_servers.bitlody]\r\ncommand", 0) == 0);
}
