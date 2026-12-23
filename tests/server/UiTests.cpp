// Commands that look at the window or operate it, with and without one.
#include "Support.h"

#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::test;

namespace {

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// A track with a clip of eight notes, and what they are called.
struct Song {
    TrackId track, other;
    ClipId clip;
    std::vector<NoteId> notes;
};
Song fill(App& app) {
    Song s;
    REQUIRE(app.song().edit({"Prepare", Actor::user()}, [&](Project& p) -> Result<void> {
        for (const char* name : {"Lead", "Bass", "Bass"}) {
            Track t;
            t.id = p.makeId<TrackId>();
            t.name = name;
            (s.track ? s.other : s.track) = t.id;
            if (std::string(name) == "Lead") {
                Clip c;
                c.id = s.clip = p.makeId<ClipId>();
                c.name = "Hook";
                c.length = 8 * kTicksPerBeat;
                MidiContent content;
                for (int i = 0; i < 8; ++i) {
                    Note n;
                    n.id = p.makeId<NoteId>();
                    n.start = i * kTicksPerBeat;
                    n.length = kTicksPerBeat / 2;
                    n.pitch = 60 + i;
                    s.notes.push_back(n.id);
                    content.notes.push_back(n);
                }
                c.midi = Cow<MidiContent>(std::move(content));
                t.clips.push_back(Cow<Clip>(std::move(c)));
            }
            p.tracks.push_back(Cow<Track>(std::move(t)));
        }
        return {};
    }));
    return s;
}

// A window that writes down what it is asked for.
struct Window {
    std::vector<std::string> asked;
    void open(Session& s) {
        s.ui.screenshot = [this](const std::string& panel, int scale) -> Result<CommandImage> {
            if (panel == "nope") return makeError("not_found", "There is no panel \"nope\".", "ui_layout lists them.");
            asked.push_back("screenshot " + panel + " x" + std::to_string(scale));
            // The first 24 bytes of a PNG, 640 x 360
            return CommandImage{"image/png", {0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 2, 128, 0, 0, 1, 104}, ""};
        };
        s.ui.layout = [] {
            return Json{{"width", 1280}, {"height", 720}, {"controls", {{{"id", "play"}, {"x", 10}, {"y", 4}, {"w", 24}, {"h", 24}, {"text", "Play"}}, {{"id", "mixer"}, {"x", 0}, {"y", 400}, {"w", 1280}, {"h", 320}}}}};
        };
        s.ui.input = [this](const Json& event) -> Result<void> {
            if (event.value("type", "") == "bad") return makeError("invalid_params", "unknown type \"bad\"", "click, drag, key...");
            asked.push_back("input " + event.dump());
            return {};
        };
        s.ui.toast = [this](const std::string& text, const std::string& kind) { asked.push_back(kind + ": " + text); };
        s.ui.reveal = [this](TrackId t, ClipId c, DeviceId) { asked.push_back("reveal " + t.str() + " " + c.str()); };
        s.ui.requestQuit = [this] { asked.push_back("quit"); };
    }
};

}  // namespace

TEST_CASE("Ui: without a window", "[ui]") {
    App app;
    fill(app);
    for (const auto& [name, params] : std::vector<std::pair<std::string, Json>>{{"ui_screenshot", Json::object()}, {"ui_layout", Json::object()}, {"ui_input", {{"events", {{{"type", "click"}}}}}}, {"ui_toast", {{"text", "hi"}}}, {"ui_reveal", {{"track", "Lead"}}}}) {
        INFO(name);
        const auto r = app.ai(name, params);
        REQUIRE_FALSE(r);
        CHECK(r.error().code == "no_window");
        CHECK(contains(r.error().message, "without a window"));
        CHECK(contains(r.error().hint, "--headless"));
    }
    CHECK_FALSE(app.ai("app_quit"));            // nobody to ask
    // What is selected is known all the same
    const auto state = app.ai("ui_state");
    REQUIRE(state);
    CHECK(contains(state->text, "none (headless)"));
    CHECK(contains(state->text, "selected: "));
    CHECK(app.ai("ui_show", {{"panel", "mixer"}}));
    CHECK(app.ai("app_status")->data["window"] == false);
}

TEST_CASE("Ui: the window of a plug-in", "[ui]") {
    App app;
    fill(app);
    // One of ours, and a plug-in that is not on this computer
    DeviceId own, id;
    REQUIRE(app.session().document().edit(EditInfo("Test"), [&](Project& p) -> Result<void> {
        Device d;
        d.id = own = p.makeId<DeviceId>();
        d.type = "eq";
        p.editTrack(p.tracks.front()->id)->devices.push_back(d);
        d.id = id = p.makeId<DeviceId>();
        d.type = "plugin";
        d.plugin.name = "Far Away";
        p.editTrack(p.tracks.front()->id)->devices.push_back(std::move(d));
        return {};
    }));
    const auto builtIn = app.ai("plugin_window", {{"device", own.str()}});
    REQUIRE_FALSE(builtIn);
    CHECK(contains(builtIn.error().message, "built-in"));
    const auto headless = app.ai("plugin_window", {{"device", id.str()}});
    REQUIRE_FALSE(headless);
    CHECK(headless.error().code == "no_window");

    std::vector<bool> asked;
    app.session().ui.pluginWindow = [&](DeviceId d, bool open) { CHECK(d == id); asked.push_back(open); };
    const auto missing = app.ai("plugin_window", {{"device", id.str()}});
    REQUIRE_FALSE(missing);
    CHECK(contains(missing.error().message, "Far Away"));
    CHECK(asked.empty());
    CHECK(app.ai("plugin_window", {{"device", id.str()}, {"visible", false}}));
    CHECK(asked == std::vector<bool>{false});
}

TEST_CASE("Ui: select by name or id", "[ui]") {
    App app;
    const Song s = fill(app);
    EditorState& e = app.session().editor();
    int told = 0;
    const auto connection = e.changed.connect([&] { ++told; });

    REQUIRE(app.ai("ui_select", {{"clip", "hook"}}));
    CHECK(e.clip == s.clip);
    CHECK(e.track == s.track);                  // where it lies
    CHECK(e.clips == std::vector<ClipId>{s.clip});
    CHECK(told == 1);
    REQUIRE(app.ai("ui_select", {{"notes", {s.notes[1].str(), s.notes[3].str()}}, {"from", "1:3"}, {"to", 3}}));
    CHECK(e.notes == std::vector<NoteId>{s.notes[1], s.notes[3]});
    CHECK(e.rangeStart == 2 * kTicksPerBeat);
    CHECK(e.rangeEnd == 8 * kTicksPerBeat);
    const auto state = app.ai("ui_state");
    REQUIRE(state);
    INFO(state->text);
    CHECK(contains(state->text, "track " + s.track.str() + " Lead"));
    CHECK(contains(state->text, "2 notes " + s.notes[1].str() + " " + s.notes[3].str()));
    CHECK(contains(state->text, "time 1:3 to 3:1"));
    CHECK(state->data["range"]["from"] == 2);
    CHECK(state->data["clip"] == s.clip.str());

    REQUIRE(app.ai("ui_select", {{"clear", true}}));
    CHECK(e.clips.empty());
    CHECK(e.notes.empty());
    CHECK(e.rangeEnd == e.rangeStart);

    // Mistakes change nothing
    told = 0;
    const auto message = [&](Json params) {
        const auto r = app.ai("ui_select", std::move(params));
        REQUIRE_FALSE(r);
        return r.error().message + " " + r.error().hint;
    };
    CHECK(contains(message({{"track", "Bass"}}), "2 tracks called \"Bass\""));
    CHECK(contains(message({{"track", "Drums"}}), "Lead"));
    CHECK(contains(message({{"clip", "x"}, {"track", "Lead"}}), "no clip"));
    CHECK(contains(message({{"clip", "Hook"}, {"notes", {"n999"}}}), "no note"));
    CHECK(contains(message({{"from", "1:5"}, {"to", 3}}), "beats 1 to 4"));
    CHECK(contains(message({{"from", "0"}, {"to", 3}}), "count from 1"));
    CHECK(contains(message({{"from", "x"}, {"to", 3}}), "no position"));
    CHECK(contains(message({{"from", 5}, {"to", 3}}), "not after"));
    CHECK(contains(message({{"from", 5}}), "both"));
    CHECK(contains(message({{"from", "99999999999"}, {"to", 3}}), "no position"));
    CHECK(told == 0);
    CHECK(e.clips.empty());
    CHECK(app.song().history().size() == 1);    // looking and selecting are no edits
}

TEST_CASE("Ui: with a window", "[ui]") {
    App app;
    const Song s = fill(app);
    Window window;
    window.open(app.session());

    const Json picture = app.tool("ui_screenshot", {{"panel", "mixer"}, {"scale", 2}});
    CHECK(textOf(picture) == "mixer, 640 x 360 pixels.");
    CHECK(picture["content"][1]["type"] == "image");
    CHECK(app.tool("ui_screenshot", {{"panel", "nope"}})["isError"] == true);
    CHECK(app.tool("ui_screenshot", {{"scale", 9}})["isError"] == true);

    const auto layout = app.ai("ui_layout");
    REQUIRE(layout);
    CHECK(contains(layout->text, "play 10,4 24x24: Play"));
    CHECK(layout->data["controls"].size() == 2);
    CHECK(app.ai("ui_layout", {{"filter", "MIX"}})->data["controls"].size() == 1);

    REQUIRE(app.ai("ui_input", {{"events", {{{"type", "click"}, {"target", "play"}}, {{"type", "key"}, {"key", "space"}}}}}));
    const auto wrong = app.ai("ui_input", {{"events", {{{"type", "click"}, {"target", "play"}}, {{"type", "bad"}}}}});
    REQUIRE_FALSE(wrong);
    CHECK(contains(wrong.error().message, "events[1]"));
    CHECK(contains(wrong.error().message, "before it have been carried out"));
    REQUIRE(app.ai("ui_toast", {{"text", "Done"}, {"kind", "success"}}));
    CHECK_FALSE(app.ai("ui_toast", {{"text", "Done"}, {"kind", "loud"}}));
    REQUIRE(app.ai("ui_reveal", {{"clip", "Hook"}}));
    CHECK_FALSE(app.ai("ui_reveal"));
    REQUIRE(app.ai("app_quit"));
    CHECK(window.asked == std::vector<std::string>{"screenshot mixer x2", R"(input {"type":"click","target":"play"})", R"(input {"type":"key","key":"space"})", R"(input {"type":"click","target":"play"})", "success: Done", "reveal  " + s.clip.str(), "quit"});
    CHECK(app.ai("app_status")->data["window"] == true);
}

TEST_CASE("Ui: panels", "[ui]") {
    App app;
    EditorState& e = app.session().editor();
    REQUIRE(app.ai("ui_show", {{"panel", "mixer"}}));
    CHECK(e.dock == DockTab::mixer);
    REQUIRE(app.ai("ui_show", {{"panel", "piano_roll"}, {"visible", false}}));      // it was not open
    CHECK(e.dock == DockTab::mixer);
    REQUIRE(app.ai("ui_show", {{"panel", "mixer"}, {"visible", false}}));
    CHECK(e.dock == DockTab::none);
    REQUIRE(app.ai("ui_show", {{"panel", "ai_panel"}}));
    CHECK(e.aiPanelOpen);
    REQUIRE(app.ai("ui_show", {{"panel", "browser"}, {"visible", false}}));
    CHECK_FALSE(e.browserOpen);
    CHECK_FALSE(app.ai("ui_show", {{"panel", "kitchen"}}));
}
