// Finding and running the commands that are not tools of their own.
#include "Support.h"

#include "api/server/CommandSearch.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::test;

namespace {

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
Json step(const std::string& command, Json params = Json::object()) { return {{"command", command}, {"params", std::move(params)}}; }

// Names and titles as the real song commands have them.
CommandRegistry likeTheRealOnes() {
    CommandRegistry r;
    const auto add = [&](const char* name, const char* title, const char* titleZh, const char* description, std::vector<CommandParam> params = {}) {
        Command c;
        c.name = name;
        c.title = title;
        c.titleZh = titleZh;
        c.description = description;
        c.params = std::move(params);
        c.run = [](CommandContext&, const Args&) { return success(); };
        r.add(std::move(c));
    };
    add("clip_split", "Split clip", "切开片段", "Cuts clips in two at a position.");
    add("clip_duplicate", "Duplicate clip", "复制片段", "Puts copies of clips behind them or at a position.");
    add("clip_remove", "Delete clip", "删除片段", "Deletes clips.");
    add("notes_transform", "Transform notes", "变换音符", "Quantize, transpose, humanize and more for the notes of a clip.");
    add("track_add", "Add track", "添加轨道", "Adds a track.");
    add("track_set", "Change track", "修改轨道", "Changes tracks.", {optional("name", schema::text("New name")), optional("level", schema::raw("Volume in dB")), optional("mute", schema::boolean("")), optional("solo", schema::boolean(""))});
    add("track_remove", "Delete track", "删除轨道", "Removes tracks with everything on them.");
    add("tempo_set", "Set tempo", "设置速度", "Sets the tempo, for the whole song or from a position.", {required("bpm", schema::number("", 20, 400))});
    add("time_delete", "Delete time", "删除时间", "Removes a part of the song on all tracks.");
    add("song_save", "Save song", "保存歌曲", "Writes the song to its file.");
    add("song_save_as", "Save song as", "歌曲另存为", "Writes the song to a new file.");
    add("song_open", "Open song", "打开歌曲", "Opens a .bitlody file.");
    add("export_audio", "Export audio", "导出音频", "Renders the song to a file.");
    add("transport_record", "Record", "录音", "Starts recording on the armed tracks.");
    add("settings_set", "Change setting", "修改设置", "Changes a setting of the app: ui.theme, ui.language.");
    add("ui_screenshot", "Screenshot", "截图", "A picture of the window.");
    add("metronome_toggle", "Metronome", "节拍器", "Switches the click on or off.");
    add("edit_undo", "Undo", "撤销", "Takes back the last step.");
    return r;
}

std::string first(const CommandRegistry& r, const std::string& query) {
    const auto found = server::searchCommands(r, query);
    return found.empty() ? "" : found.front()->name;
}

}  // namespace

TEST_CASE("Search: the right command comes first", "[search]") {
    const auto r = likeTheRealOnes();
    const std::pair<const char*, const char*> english[] = {
        {"split clip", "clip_split"},     {"split a clip at bar 9", "clip_split"}, {"cut a clip in two", "clip_split"}, {"SAVE", "song_save"},           {"save song as", "song_save_as"},
        {"how do I save the song", "song_save"}, {"mute", "track_set"},            {"rename a track", "track_set"},     {"delete track", "track_remove"}, {"delete a clip", "clip_remove"},
        {"quantise notes", "notes_transform"}, {"change the tempo", "tempo_set"},  {"bpm", "tempo_set"},                {"export wav", "export_audio"},   {"bounce", "export_audio"},
        {"recording", "transport_record"}, {"theme", "settings_set"},              {"screenshots", "ui_screenshot"},    {"clip_duplicate", "clip_duplicate"}, {"copy a clip", "clip_duplicate"},
        {"undo", "edit_undo"},            {"make a new track", "track_add"},       {"make the track louder", "track_set"}, {"turn the click off", "metronome_toggle"},
    };
    for (const auto& [query, expected] : english) {
        INFO(query);
        CHECK(first(r, query) == expected);
    }
    const std::pair<const char*, const char*> chinese[] = {
        {"分割片段", "clip_split"}, {"把片段切开", "clip_split"}, {"保存", "song_save"}, {"另存为", "song_save_as"}, {"静音这个轨道", "track_set"}, {"改速度", "tempo_set"}, {"导出", "export_audio"},
        {"录音", "transport_record"}, {"节拍器", "metronome_toggle"}, {"撤销", "edit_undo"}, {"截图", "ui_screenshot"}, {"删除轨道", "track_remove"}, {"复制片段", "clip_duplicate"}, {"移调", "notes_transform"},
    };
    for (const auto& [query, expected] : chinese) {
        INFO(query);
        CHECK(first(r, query) == expected);
    }
    CHECK(server::searchCommands(r, "").empty());
    CHECK(server::searchCommands(r, "the of and").empty());
    CHECK(server::searchCommands(r, "xyzzy").empty());
    CHECK(server::searchCommands(r, "\xff\xfe\xe4").empty());                    // broken UTF-8
    CHECK(first(r, std::string(5000, 'a') + " split clip") == "clip_split");
}

TEST_CASE("Search: what the AI gets to read", "[search]") {
    App app;
    const std::string text = app.text("command_search", {{"query", "undo"}});
    INFO(text);
    CHECK(contains(text, "command_run {\"command\": name"));
    CHECK(contains(text, "edit_undo [control]"));
    const std::string volume = app.text("command_search", {{"query", "change the volume of a track"}});
    INFO(volume);
    CHECK(contains(volume, "track_volume [edit] Change volume in the song."));
    CHECK(contains(volume, "  db (required): Level in dB. number, -96 to 12"));                // can be run without asking again
    CHECK(contains(volume, "This one is also a tool of its own."));
    CHECK(contains(app.text("command_search", {{"query", "xyzzy"}}), "All commands: "));        // never a dead end
    const auto limited = app.ai("command_search", {{"query", "track"}, {"limit", 1}});
    REQUIRE(limited);
    CHECK(limited->data["commands"].size() == 1);

    CHECK(contains(app.text("command_describe", {{"command", "slow"}}), "ms (required)"));
    CHECK(contains(app.ai("command_describe", {{"command", "track_ad"}}).error().hint, "track_add"));
    const auto all = app.ai("command_list");
    REQUIRE(all);
    CHECK(all->data["commands"].size() == app.session().commands().all().size());
}

TEST_CASE("Run: one command is run as itself", "[run]") {
    App app;
    CHECK(contains(app.text("command_run", step("track_add", {{"name", "Bass"}})), "Added track"));
    CHECK(app.song().history().back().label == "Add track");
    CHECK(app.session().activity().latest()->command == "track_add");
    CHECK(app.session().activity().latest()->title == "Add track");
    CHECK(app.tool("command_run", step("track_add"))["isError"] == true);
    CHECK(contains(textOf(app.tool("command_run", step("track_ad"))), "Did you mean track_add"));
    CHECK(app.tool("command_run")["isError"] == true);
    CHECK(app.tool("command_run", step("command_run"))["isError"] == true);
    CHECK(app.tool("command_run", {{"command", "track_add"}, {"commands", Json::array({step("song_read")})}})["isError"] == true);
    CHECK(app.text("command_run", step("slow", {{"ms", 40}})) == R"({"steps":2})");             // also those that answer later
    // Clients that write objects as text
    CHECK(contains(app.text("command_run", {{"command", "track_add"}, {"params", R"({"name":"As text"})"}}), "As text"));
    CHECK(contains(app.text("command_run", {{"commands", R"([{"command":"track_add","params":{"name":"List as text"}}])"}}), "List as text"));
    CHECK(app.trackNames() == std::vector<std::string>{"Bass", "As text", "List as text"});
    // From the palette or another program, without unwrapping
    REQUIRE(app.user("song_read"));
}

TEST_CASE("Run: a list is one step, with references", "[run]") {
    App app;
    const Json list = {step("track_add", {{"name", "Lead"}}), step("track_volume", {{"track", "$1.track"}, {"db", -9}}), step("track_rename", {{"track", "$1.track"}, {"name", "$oloist"}}), step("song_read")};
    const auto r = app.ai("command_run", {{"commands", list}, {"label", "A soloist"}});
    REQUIRE(r);
    INFO(r->text);
    CHECK(contains(r->text, "1. track_add: Added track"));
    CHECK(contains(r->text, "2. track_volume: {}"));
    CHECK(contains(r->text, "4. song_read: "));
    CHECK(r->data["results"].size() == 4);
    CHECK(app.trackNames() == std::vector<std::string>{"$oloist"});
    CHECK(app.song().project().tracks[0]->volumeDb == -9.0);
    REQUIRE(app.song().history().size() == 1);
    CHECK(app.song().history()[0].label == "A soloist");
    REQUIRE(app.user("edit_undo"));
    CHECK(app.trackNames().empty());
}

TEST_CASE("Run: a list with a mistake changes nothing", "[run]") {
    App app;
    REQUIRE(app.user("track_add", {{"name", "Mine"}}));
    const auto revision = app.song().history().size();
    const auto run = [&](Json list) {
        const auto r = app.ai("command_run", {{"commands", std::move(list)}});
        REQUIRE_FALSE(r);
        CHECK(app.trackNames() == std::vector<std::string>{"Mine"});
        CHECK(app.song().history().size() == revision);
        INFO(r.error().message);
        CHECK(contains(r.error().message, "othing was changed"));
        return r.error();
    };
    CHECK(run({step("track_add", {{"name", "A"}}), step("track_volume", {{"track", "t99"}, {"db", 0}})}).message == "command 2 (track_volume): There is no track t99. Nothing was changed.");
    CHECK(contains(run({step("track_add", {{"name", "A"}}), step("track_volume", {{"track", "$1.trak"}, {"db", 0}})}).hint, "Command 1 answers with track."));
    CHECK(contains(run({step("track_add", {{"name", "A"}}), step("track_volume", {{"track", "$3.track"}, {"db", 0}})}).message, "has not run yet"));
    CHECK(contains(run({step("track_add", {{"name", "A"}}), step("track_add", {{"name", "$0.track"}})}).message, "has not run yet"));
    run({step("track_add", {{"name", "A"}}), step("track_add", {{"name", "$1.track[x]"}})});
    run({step("track_add", {{"name", "A"}}), step("track_add", {{"name", "$1.track.more"}})});
    run({step("track_add", {{"name", "A"}}), step("half_done")});
    CHECK(contains(run({step("track_add", {{"name", "A"}}), step("track_ad")}).hint, "track_add"));
    CHECK(run({step("track_add", {{"name", "A"}}), step("slow", {{"ms", 1}})}).code == "not_allowed");       // cannot be taken back
    CHECK(run({step("track_add", {{"name", "A"}}), step("song_new")}).code == "not_allowed");
    CHECK(run({step("command_run", {{"command", "track_add"}})}).code == "not_allowed");
    Json many = Json::array();
    for (int i = 0; i < 201; ++i) many.push_back(step("song_read"));
    CHECK_FALSE(app.ai("command_run", {{"commands", many}}));
    CHECK_FALSE(app.ai("command_run", {{"commands", Json::array()}}));
    CHECK_FALSE(app.ai("command_run", {{"commands", {1, 2}}}));
    // A "$" that is no reference stays what it is
    REQUIRE(app.ai("command_run", {{"commands", {step("track_add", {{"name", "$1"}}), step("track_add", {{"name", "$1 and more.x"}}), step("track_add", {{"name", "costs $1.50"}})}}}));
    CHECK(app.trackNames() == std::vector<std::string>{"Mine", "$1", "$1 and more.x", "costs $1.50"});
}

TEST_CASE("Run: warnings and pictures of a list", "[run]") {
    App app;
    const Json result = app.tool("command_run", {{"commands", {step("track_add", {{"name", "Loud"}, {"volume", 9}}), step("picture")}}});
    CHECK(contains(textOf(result), "\n! command 1: this is loud"));
    CHECK(result["content"].back()["type"] == "image");
}

TEST_CASE("Run: lists go into the open proposal", "[run][proposal]") {
    App app;
    REQUIRE(app.ai("proposal", {{"action", "begin"}, {"title", "Two voices"}}));
    REQUIRE(app.ai("command_run", {{"commands", {step("track_add", {{"name", "A"}}), step("track_add", {{"name", "B"}})}}}));
    CHECK(app.trackNames().empty());
    const auto text = app.ai("song_read")->text;
    CHECK(contains(text, " B "));
}
