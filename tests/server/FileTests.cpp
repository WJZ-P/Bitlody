// Everything on the disk: songs, settings, and the files with which other programs find the server.
#include "Support.h"

#include "api/server/ClientSetup.h"
#include "api/server/Discovery.h"

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::test;
using namespace bitlody::server;

namespace {

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
std::string pathOf(const juce::File& f) { return f.getFullPathName().replaceCharacter('\\', '/').toStdString(); }

// Somebody else on the port.
int occupy(juce::StreamingSocket& socket, int port = 0) {
    REQUIRE(socket.createListener(port, "127.0.0.1"));
    return socket.getBoundPort();
}

AppOptions in(const TempFolder& temp, int port = 0) {
    AppOptions o;
    o.settingsDir = temp.folder;
    o.port = port;
    return o;
}

}  // namespace

// ----------------------------------------------------------------------------------------------- songs
TEST_CASE("Songs: save, open, new", "[songs]") {
    TempFolder temp;
    App app;
    const auto file = temp.folder.getChildFile("Night Bus.bitlody");
    CHECK(app.ai("song_save").error().code == "no_file");
    REQUIRE(app.ai("track_add", {{"name", "Bass"}}));
    const auto saved = app.ai("song_save_as", {{"path", pathOf(temp.folder) + "/Night Bus"}});          // without the extension
    REQUIRE(saved);
    CHECK(file.existsAsFile());
    CHECK(saved->data["path"] == pathOf(file));
    CHECK(app.song().project().name == "Night Bus");
    CHECK_FALSE(app.song().isModified());

    REQUIRE(app.ai("track_add", {{"name", "Lead"}}));
    // Unsaved work is never lost by a command, whoever sends it
    CHECK(app.ai("song_new").error().code == "unsaved_changes");
    CHECK(app.user("song_new").error().code == "unsaved_changes");
    CHECK(app.ai("song_open", {{"path", pathOf(file)}}).error().code == "unsaved_changes");
    CHECK(app.trackNames().size() == 2);
    REQUIRE(app.ai("song_save"));
    REQUIRE(app.ai("song_new"));
    CHECK(app.trackNames().empty());
    CHECK(app.session().songFile() == juce::File());

    const auto opened = app.ai("song_open", {{"path", pathOf(file)}});
    REQUIRE(opened);
    CHECK(contains(opened->text, "\"Night Bus\", 2 tracks"));
    CHECK(app.trackNames() == std::vector<std::string>{"Bass", "Lead"});
    REQUIRE(app.ai("track_add", {{"name", "Junk"}}));
    REQUIRE(app.ai("song_open", {{"path", "night bus"}, {"discard", true}}));                             // known from before, by name
    CHECK(app.trackNames().size() == 2);

    // Only a name: next to the open song
    REQUIRE(app.ai("song_save_as", {{"path", "Second: take/2"}}).error().code == "invalid_params");
    REQUIRE(app.ai("song_save_as", {{"path", "Second take"}}));
    CHECK(temp.folder.getChildFile("Second take.bitlody").existsAsFile());
    const auto exists = app.ai("song_save_as", {{"path", pathOf(file)}});
    REQUIRE_FALSE(exists);
    CHECK(exists.error().code == "exists");
    REQUIRE(app.ai("song_save_as", {{"path", pathOf(file)}, {"overwrite", true}}));

    const auto recent = app.ai("song_recent");
    REQUIRE(recent);
    CHECK(recent->data["songs"].size() == 2);
    CHECK(contains(recent->text, "120 BPM"));
    CHECK(recent->data["songs"][0]["name"] == "Night Bus");
}

TEST_CASE("Songs: files that are not there or broken", "[songs]") {
    TempFolder temp;
    App app;
    REQUIRE(app.user("track_add", {{"name", "Mine"}}));
    const auto open = [&](const std::string& path) {
        const auto r = app.ai("song_open", {{"path", path}, {"discard", true}});
        REQUIRE_FALSE(r);
        CHECK(app.trackNames() == std::vector<std::string>{"Mine"});
        return r.error();
    };
    CHECK(open(pathOf(temp.folder.getChildFile("no.bitlody"))).code == "not_found");
    CHECK(open("some/where.bitlody").code == "invalid_params");
    CHECK(open("").code == "invalid_params");
    CHECK(open("  ").code == "invalid_params");
    const auto broken = temp.folder.getChildFile("broken.bitlody");
    REQUIRE(broken.replaceWithText("{\"format\": 1, \"tracks\": ["));
    open(pathOf(broken));
    REQUIRE(broken.replaceWithText("PNG"));
    open(pathOf(broken));
    // A folder that cannot be made: its name is taken by a file
    CHECK_FALSE(app.ai("song_save_as", {{"path", pathOf(broken) + "/sub/x.bitlody"}}));
    CHECK(app.song().isModified());
}

// -------------------------------------------------------------------------------------------- settings
TEST_CASE("Settings: read, change, bring back", "[settings]") {
    App app;
    REQUIRE(app.ai("settings_set", {{"key", "ui.theme"}, {"value", "paper"}}));
    CHECK(app.session().settings().get("ui.theme", std::string()) == "paper");
    CHECK(app.ai("settings_get", {{"key", "ui.theme"}})->data["value"] == "paper");
    CHECK(contains(app.ai("settings_get")->text, "ui.theme = \"paper\""));
    REQUIRE(app.ai("settings_set", {{"key", "ui.theme"}}));             // no value: the default again
    CHECK(app.session().settings().get("ui.theme", std::string("slate")) == "slate");
    CHECK(contains(app.ai("settings_get", {{"key", "ui.theme"}})->text, "not set"));
    CHECK_FALSE(app.ai("settings_set", {{"key", "a b"}, {"value", 1}}));
    CHECK_FALSE(app.ai("settings_set", {{"key", ""}, {"value", 1}}));
    CHECK_FALSE(app.ai("settings_set", {{"value", 1}}));
}

TEST_CASE("Settings: secrets stay secret", "[settings]") {
    App app;
    app.session().settings().set("ai.apiKey", "sk-very-secret");
    app.session().settings().set("ai.token", "t0k3n");
    const auto all = app.ai("settings_get");
    REQUIRE(all);
    CHECK_FALSE(contains(all->text + all->data.dump(), "very-secret"));
    CHECK_FALSE(contains(all->text + all->data.dump(), "t0k3n"));
    CHECK_FALSE(contains(app.ai("settings_get", {{"key", "ai.apiKey"}})->data.dump(), "very-secret"));
    CHECK(app.ai("settings_set", {{"key", "ai.apiKey"}, {"value", "x"}}).error().code == "not_allowed");
    CHECK(app.session().settings().get("ai.apiKey", std::string()) == "sk-very-secret");
    CHECK_FALSE(contains(app.ai("app_status")->text + app.ai("app_status")->data.dump(), app.server().token()));
}

TEST_CASE("Status, guide and setup are there", "[settings]") {
    App app;
    REQUIRE(app.ai("track_add", {{"name", "Bass"}}));
    const auto status = app.ai("app_status");
    REQUIRE(status);
    CHECK(contains(status->text, BITLODY_VERSION));
    CHECK(contains(status->text, app.server().url()));
    CHECK(status->data["song"]["modified"] == true);
    const auto guide = app.ai("guide");
    REQUIRE(guide);
    CHECK(guide->text.size() > 2000);
    CHECK(guide->text.rfind("Bitlody is ", 0) == 0);
    CHECK_FALSE(contains(guide->text, "<!--"));
    const auto setup = app.ai("client_setup");
    REQUIRE(setup);
    CHECK(setup->data["clients"].size() == clientIds().size());
    CHECK(app.ai("client_setup", {{"client", "codex"}})->data["clients"].size() == 1);
    CHECK_FALSE(app.ai("client_setup", {{"client", "nobody"}}));
}

TEST_CASE("Setup texts are valid", "[settings]") {
    const juce::File home("/home/m e"), cli("/opt/Bit Lody/bitlody-cli");
    for (const auto& id : clientIds()) {
        const auto s = clientSetup(id, cli, home);
        REQUIRE(s);
        INFO(id << ": " << s->text);
        CHECK_FALSE(s->title.empty());
        CHECK_FALSE(s->note.empty());
        CHECK_FALSE(s->noteZh.empty());
        CHECK_FALSE(s->files.empty());
        if (!s->command.empty()) CHECK(contains(s->command, "\"" + cli.getFullPathName().toStdString() + "\" mcp"));
        if (s->toml) CHECK(contains(s->text, "command = \""));
        else CHECK(Json::parse(s->text)["mcpServers"]["bitlody"]["args"] == Json::array({"mcp"}));
    }
    CHECK_FALSE(clientSetup("nobody", cli, home));
}

// ------------------------------------------------------------------------------------------- discovery
TEST_CASE("Discovery: how other programs find the server", "[discovery]") {
    TempFolder temp;
    std::string token;
    {
        App app(in(temp));
        const auto file = discoveryFile(temp.folder, app.port());
        REQUIRE(pumpUntil([&] { return file.existsAsFile() && temp.folder.getChildFile("mcp-cache.json").existsAsFile(); }));
        const auto d = readDiscovery(file);
        REQUIRE(d);
        CHECK(d->port == app.port());
        CHECK(d->token == app.server().token());
        CHECK(d->version == BITLODY_VERSION);
        CHECK(d->app.size() > 3);
        const Json status = app.get("/status").json();
        CHECK(status["instance"] == d->instance);
        CHECK(status["pid"] == d->pid);
        token = app.server().token();
        CHECK(token.size() == 48);
       #if !JUCE_WINDOWS
        // Other users of this computer must not read the token
        for (const auto& secret : {file, temp.folder.getChildFile("api-token")}) {
            const auto permissions = std::filesystem::status(secret.getFullPathName().toStdString()).permissions();
            CHECK((permissions & (std::filesystem::perms::group_all | std::filesystem::perms::others_all)) == std::filesystem::perms::none);
        }
       #endif
        const Json cache = Json::parse(temp.folder.getChildFile("mcp-cache.json").loadFileAsString().toStdString());
        CHECK(cache["tools"] == app.modern("tools/list").json()["result"]["tools"]);
        CHECK(cache["commands"].size() == app.session().commands().all().size());
        CHECK_FALSE(contains(cache.dump(), token));
        app.session().setServer(nullptr);
        CHECK_FALSE(file.existsAsFile());
        CHECK(temp.folder.findChildFiles(juce::File::findFiles, false, "*.tmp").isEmpty());
    }
    App again(in(temp));
    CHECK(again.server().token() == token);     // clients have it in their configuration
}

TEST_CASE("Discovery: damaged files do no harm", "[discovery]") {
    TempFolder temp;
    REQUIRE(temp.folder.getChildFile("api-token").replaceWithText("short"));
    for (const char* text : {"", "[]", "{}", "{\"port\":\"x\"}", "{\"port\":70000,\"token\":\"t\"}", "{\"port\":80}", "\xff\xfe"}) {
        const auto file = temp.folder.getChildFile("server-1.json");
        REQUIRE(file.replaceWithText(juce::String::fromUTF8(text)));
        CHECK_FALSE(readDiscovery(file));
    }
    CHECK_FALSE(readDiscovery(temp.folder.getChildFile("missing.json")));
    // A program that crashed left this behind
    Discovery dead;
    dead.port = 1;
    dead.token = "x";
    dead.instance = "old";
    REQUIRE(writePrivateFile(discoveryFile(temp.folder, 1), dead.toJson().dump()));
    App app(in(temp));
    CHECK(app.server().token().size() == 48);
    REQUIRE(pumpUntil([&] { return !discoveryFile(temp.folder, 1).existsAsFile(); }));
    CHECK(app.get("/status").status == 200);
}

TEST_CASE("Ports: a second Bitlody takes the next one at once", "[ports]") {
    TempFolder temp;
    App first(in(temp));
    REQUIRE(pumpUntil([&] { return discoveryFile(temp.folder, first.port()).existsAsFile(); }));
    const int port = first.port();
    App second(in(temp, port));
    CHECK_FALSE(second.server().isRunning());
    CHECK(contains(second.server().error(), "busy"));
    CHECK(second.server().url().empty());
    REQUIRE(pumpUntil([&] { return second.server().isRunning(); }, 4000));
    CHECK(second.port() > port);
    CHECK(contains(second.server().notice(), "Another Bitlody uses port " + std::to_string(port)));
    CHECK(second.server().error().empty());
    CHECK(second.server().token() == first.server().token());
    REQUIRE(pumpUntil([&] { return readDiscoveries(temp.folder).size() == 2; }));
    CHECK(readDiscoveries(temp.folder).front().port == port);           // the oldest first
    // Each answers for its own song
    REQUIRE(second.user("track_add", {{"name", "Second"}}));
    CHECK(contains(second.text("song_read"), "Second"));
    CHECK_FALSE(contains(first.text("song_read"), "Second"));
    CHECK(contains(second.ai("app_status")->text, "Another Bitlody"));
    first.session().setServer(nullptr);
    CHECK(readDiscoveries(temp.folder).size() == 1);
}

TEST_CASE("Ports: a port that becomes free again is kept", "[ports]") {
    auto other = std::make_unique<juce::StreamingSocket>();
    const int port = occupy(*other);
    AppOptions options;
    options.port = port;
    App app(options);
    int told = 0;
    const auto connection = app.server().stateChanged.connect([&] { ++told; });
    CHECK_FALSE(app.server().isRunning());
    pump(700);
    CHECK_FALSE(app.server().isRunning());
    other.reset();
    REQUIRE(pumpUntil([&] { return app.server().isRunning(); }, 4000));
    CHECK(app.port() == port);
    CHECK(app.server().notice().empty());
    pump(50);
    CHECK(told >= 1);
    CHECK(app.get("/status").status == 200);
}

TEST_CASE("Ports: another program keeps it", "[ports][slow]") {
    juce::StreamingSocket other;
    const int port = occupy(other);
    AppOptions options;
    options.port = port;
    App app(options);
    REQUIRE(pumpUntil([&] { return app.server().isRunning(); }, 15000));
    CHECK(app.port() > port);
    CHECK(contains(app.server().notice(), "Another program uses port " + std::to_string(port)));
    CHECK(app.get("/status").status == 200);
}

TEST_CASE("Ports: closing while it still searches", "[ports][shutdown]") {
    juce::StreamingSocket other;
    AppOptions options;
    options.port = occupy(other);
    App app(options);
    CHECK_FALSE(app.server().isRunning());
    pump(100);
    const auto start = juce::Time::getMillisecondCounter();
    app.session().setServer(nullptr);
    CHECK(juce::Time::getMillisecondCounter() - start < 700);
}
