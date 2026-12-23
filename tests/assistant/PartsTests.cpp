// The small parts of the assistant: event streams, prices, subjects, tools, what is dangerous.
#include "assistant/Conversation.h"
#include "assistant/Models.h"
#include "assistant/SecretStore.h"
#include "assistant/Sse.h"
#include "assistant/Tools.h"

#include "api/Session.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;
using namespace bitlody::assistant;

TEST_CASE("event streams may be cut anywhere") {
    const std::string stream = ": hello\n\nevent: a\ndata: 1\ndata: 2\n\ndata:{\"x\":\"é\"}\r\n\r\nevent: empty\n\nid: 7\ndata: last\r\r";
    for (std::size_t piece = 1; piece < 12; ++piece) {
        SseParser parser;
        std::vector<SseEvent> events;
        for (std::size_t i = 0; i < stream.size(); i += piece) parser.feed(std::string_view(stream).substr(i, piece), [&](const SseEvent& e) { events.push_back(e); });
        REQUIRE(events.size() == 3);
        CHECK(events[0].name == "a");
        CHECK(events[0].data == "1\n2");
        CHECK(events[1].name.empty());
        CHECK(events[1].data == "{\"x\":\"é\"}");
        CHECK(events[2].data == "last");
    }
}

TEST_CASE("prices and short numbers") {
    CHECK(findModel(kDefaultClaude) != nullptr);
    Usage u{1000000, 0, 0, 0};
    CHECK(*costOf("claude-opus-5-6", u) == Catch::Approx(4.0));
    CHECK(*costOf("claude-haiku-5-5", u) == Catch::Approx(0.5));                       // a long prompt costs more
    CHECK(*costOf("claude-haiku-5-5", {100000, 0, 0, 0}) == Catch::Approx(0.01));
    CHECK(*costOf("claude-opus-5", {0, 0, 0, 1000000}) == Catch::Approx(25.0));        // a fallback
    CHECK_FALSE(costOf("llama3", u).has_value());
    CHECK(costText(0.0) == "$0.00");
    CHECK(costText(0.004) == "<$0.01");
    CHECK(costText(1.239) == "$1.24");
    CHECK(tokenText(999) == "999");
    CHECK(tokenText(12345) == "12.3k");
    CHECK(tokenText(99990) == "100k");
    CHECK(tokenText(1234567) == "1.2M");
    CHECK(modelName("claude-opus-5-6") == "Opus 5.6");
    CHECK(modelName("openai/gpt-oss-20b") == "gpt-oss-20b");
}

TEST_CASE("texts are cut between characters") {
    CHECK(shortened("音符音符", 10) == "音符...");
    CHECK(shortened("short", 10) == "short");
    CHECK(firstLine("  one\ntwo", 50) == "one");
    CHECK(parseJson("{\"a\":[1,2]}").at("a").size() == 2);
    CHECK(parseJson("{\"a\":").is_null());
    CHECK(parseJson(std::string(500, '[')).is_null());
    CHECK(parseJson("{\"a\":\"[[[[\\\"[[\"}").is_object());
}

TEST_CASE("what a user can talk about") {
    Project song = Project::createEmpty();
    Track t;
    t.id = song.makeId<TrackId>();
    t.name = "Bass";
    Clip c;
    c.id = song.makeId<ClipId>();
    c.name = "Riff";
    c.start = 4 * 4 * kTicksPerBeat;
    c.length = 2 * 4 * kTicksPerBeat;
    Note n;
    n.id = song.makeId<NoteId>();
    n.start = 4 * kTicksPerBeat;
    c.midi.edit().notes.push_back(n);
    Device d;
    d.id = song.makeId<DeviceId>();
    d.type = "chip";
    d.name = "Chip Synth";
    t.clips.push_back(c);
    t.devices.push_back(d);
    song.tracks.push_back(t);
    song.normalise();

    EditorState editor;
    const auto line = [&](const std::string& id) {
        const auto s = subjectOf(song, editor, id);
        return s ? s->line : std::string("-");
    };
    CHECK(line(t.id.str()) == "track " + t.id.str() + " \"Bass\"");
    CHECK(line(c.id.str()) == "clip " + c.id.str() + " \"Riff\" on track " + t.id.str() + " \"Bass\", bars 5-6");
    CHECK(line(d.id.str()) == "device " + d.id.str() + " \"Chip Synth\" (chip) on track " + t.id.str() + " \"Bass\"");
    CHECK(line("bars:0-7680") == "bars 1-2 of the song");
    CHECK(line("bars:7680-0") == "-");
    CHECK(line("t999") == "-");
    CHECK(line("nonsense") == "-");
    CHECK(subjectOf(song, editor, "bars:0-7680")->label(true) == "第 1–2 小节");
    CHECK(subjectOf(song, editor, "bars:0-3840")->label(false) == "Bar 1");

    editor.track = t.id;
    editor.dock = DockTab::mixer;
    CHECK(selectedSubjects(song, editor) == std::vector<std::string>{t.id.str()});
    editor.clip = c.id;
    editor.clips = {c.id};
    CHECK(selectedSubjects(song, editor) == std::vector<std::string>{c.id.str()});
    editor.dock = DockTab::pianoRoll;
    editor.notes = {n.id};
    editor.rangeEnd = 3840;
    const auto both = selectedSubjects(song, editor);
    REQUIRE(both.size() == 2);
    CHECK(both[0] == "bars:0-3840");
    CHECK(line(both[1]) == "1 selected note in clip " + c.id.str() + " \"Riff\" on track " + t.id.str() + " \"Bass\", bars 6: " + n.id.str());

    CHECK(findSubjects(song, editor, "ba", 10).front().name == "Bass");
    CHECK(findSubjects(song, editor, "synth", 10).front().kind == Subject::Kind::device);
    CHECK(findSubjects(song, editor, "xyz", 10).empty());
    CHECK(findSubjects(song, editor, "", 2).size() == 2);
}

TEST_CASE("what is kept of a conversation") {
    Conversation c;
    c.id = "a1";
    c.title = "Test";
    Entry e;
    e.kind = Entry::Kind::user;
    e.text = "Hi";
    Subject s;
    s.kind = Subject::Kind::bars;
    s.id = "bars:0-3840";
    s.first = s.last = 1;
    e.subjects.push_back(s);
    c.entries.push_back(e);
    Turn t;
    t.usage = {1, 2, 3, 4};
    t.dollars = 0.5;
    t.priced = true;
    c.turns.push_back(t);
    c.messages = Json::parse(R"([{"role":"user","content":[{"type":"text","text":"Hi"}]},
        {"role":"assistant","content":[{"type":"thinking","thinking":"","signature":"s"},{"type":"tool_use","id":"1","name":"look","input":{}}]},
        {"role":"user","content":[{"type":"tool_result","tool_use_id":"1","content":[{"type":"text","text":"Here"},{"type":"image","source":{"data":"AAAA"}}]}]},
        {"role":"assistant","content":[{"type":"thinking","thinking":"","signature":"s"}]}])", nullptr, true);
    const auto back = Conversation::fromJson(Json::parse(dump(c.toJson())));
    REQUIRE(back);
    CHECK(back->title == "Test");
    REQUIRE(back->entries.size() == 1);
    CHECK(back->entries[0].subjects[0].label(false) == "Bar 1");
    CHECK(back->turns[0].usage.cacheWrite == 3);
    CHECK(back->turns[0].dollars == 0.5);
    REQUIRE(back->messages.size() == 3);                            // the last one was nothing but thinking
    CHECK(back->messages[1].at("content").size() == 1);
    CHECK(back->messages[2].at("content")[0].at("content")[0].at("text") == "Here\n(a picture)");
    CHECK_FALSE(Conversation::fromJson(Json::parse("[1]")));
    CHECK_FALSE(Conversation::fromJson(Json::object()));
}

TEST_CASE("the store forgets the oldest conversations") {
    ConversationStore store{juce::File()};
    for (int i = 0; i < 65; ++i) {
        Conversation c;
        c.id = "c" + std::to_string(i);
        c.title = "T" + std::to_string(i);
        c.time = i;
        store.save("song", c);
    }
    const auto all = store.list("song");
    CHECK(all.size() == 60);
    CHECK(all.front().title == "T64");
    CHECK_FALSE(store.load("song", "c0"));
    CHECK(store.load("song", "c64"));
    CHECK(store.list("other").empty());
    store.remove("song", "c64");
    CHECK(store.list("song").size() == 59);
}

TEST_CASE("secrets") {
    const auto store = memorySecrets();
    CHECK_FALSE(store->has("a"));
    CHECK(store->set("a", "1"));
    CHECK(*store->get("a") == "1");
    store->remove("a");
    CHECK_FALSE(store->get("a"));
}

TEST_CASE("tools and what is dangerous about them") {
    juce::ScopedJuceInitialiser_GUI init;
    SessionOptions o;
    o.openAudioDevice = o.startServer = false;
    auto session = createSession(o);
    REQUIRE(session->run("track_add", {{"name", "Drums"}, {"type", "group"}}));
    REQUIRE(session->run("track_add", {{"name", "Kick"}, {"group", "Drums"}}));
    REQUIRE(session->run("clip_add", {{"track", "Kick"}, {"at", 1}, {"length", "2 bars"}}));
    const Project& song = session->document().project();
    const auto danger = [&](const char* name, const Json& params) {
        const auto steps = stepsOf(session->commands(), {"1", name, params, {}});
        Danger d;
        for (const auto& s : steps)
            if (!d.any()) d = dangerOf(s, song, true);
        return d;
    };

    const Json tools = toolDefinitions(session->commands());
    CHECK(tools == toolDefinitions(session->commands()));
    for (const auto& t : tools) {
        CHECK(t.at("input_schema").at("type") == "object");
        CHECK_FALSE(t.at("description").get<std::string>().empty());
    }
    INFO("the tools have " << dump(tools).size() << " bytes");
    CHECK(dump(tools).size() < 80000);

    const Danger group = danger("track_edit", Json::parse(R"({"ops":[{"op":"add","name":"X"},{"op":"remove","track":"Drums"}]})"));
    CHECK(group.key == "remove");
    CHECK(group.title.en.find("Kick") != std::string::npos);        // it goes with the group
    CHECK_FALSE(danger("track_edit", Json::parse(R"({"ops":[{"op":"remove","track":"Drums","keep_members":true}]})")).any());
    CHECK(danger("command_run", Json::parse(R"({"command":"track_remove","params":{"track":"Kick"}})")).key == "remove");
    CHECK(danger("command_run", Json::parse(R"({"commands":[{"command":"song_read"},{"command":"tempo_set","params":{"bpm":90}}]})")).key == "tempo");
    CHECK_FALSE(danger("song_edit", Json::parse(R"({"ops":[{"op":"tempo","bpm":90,"at":"9"}]})")).any());        // a change in the middle
    CHECK_FALSE(danger("song_edit", Json::parse(R"({"ops":[{"op":"tempo","bpm":120}]})")).any());                // it is 120 already
    CHECK(danger("song_edit", Json::parse(R"({"ops":[{"op":"key","key":"A minor"}]})")).key == "key");
    CHECK(danger("export_audio", Json::parse(R"({"file":"C:\\Music\\a.wav","overwrite":true})")).title.en == "Replace the file \"a.wav\"?");
    CHECK_FALSE(danger("export_audio", Json::parse(R"({"file":"a.wav"})")).any());
    CHECK(danger("command_run", Json::parse(R"({"command":"song_new"})")).key == "discard");
    CHECK(danger("command_run", Json::parse(R"({"command":"proposal_accept"})")).key == "accept");
    CHECK_FALSE(danger("song_read", Json::object()).any());
    CHECK_FALSE(danger("no_such_thing", Json::object()).any());

    CHECK(describe(stepsOf(session->commands(), {"1", "track_edit", Json::parse(R"({"ops":[{"op":"set","track":"Kick","pan":"L"}]})"), {}}).front(), song).en == "Edit tracks · Kick");

    // Codes go where they belong.
    ToolCall call{"1", "track_edit", Json::parse(R"({"ops":[{"op":"remove","track":"Drums"},{"op":"add","name":"X"}]})"), {}};
    separateRemovals(call, song);
    REQUIRE(call.input["ops"].size() == 3);
    CHECK(addConfirmation(call, makeError("needs_ok", "2 problems.\n- ops[0] remove: This deletes it. To go ahead, repeat this operation with \"confirm\": \"abcd\".\n- ops[1] remove: x \"confirm\": \"efgh\".")));
    CHECK(call.input["ops"][0]["confirm"] == "abcd");
    CHECK(call.input["ops"][1]["confirm"] == "efgh");
    CHECK_FALSE(addConfirmation(call, makeError("needs_ok", "ops[1] remove: x", "\"confirm\": \"efgh\"")));      // nothing new
    ToolCall file{"1", "export_audio", Json::parse(R"({"file":"a.wav","overwrite":true})"), {}};
    CHECK(addConfirmation(file, makeError("needs_ok", "x", "repeat the call with \"confirm\": \"wxyz\". Without")));
    CHECK(file.input["confirm"] == "wxyz");
}

TEST_CASE("answers of tools") {
    CommandOutput out;
    out.text = "ok";
    out.warnings = {"loud"};
    out.images.push_back({"image/png", {1, 2, 3}, "The song"});
    const ToolAnswer a = toolAnswer(out, true);
    CHECK_FALSE(a.failed);
    REQUIRE(a.content.size() == 3);
    CHECK(a.content[0].at("text") == "ok\n! loud");
    CHECK(a.content[1].at("text") == "The song");
    CHECK(a.content[2].at("source").at("data") == "AQID");
    const ToolAnswer e = toolAnswer(makeError("bad", "No such track", "Try t1."), true);
    CHECK(e.failed);
    CHECK(e.content[0].at("text") == "No such track. Nothing was changed.\nTry t1.");
    CHECK(toolAnswer(success(), false).content[0].at("text") == "ok");
}
