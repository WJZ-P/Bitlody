#include "api/Session.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <atomic>
#include <thread>

using namespace bitlody;

namespace {

SessionOptions quiet() {
    SessionOptions o;
    o.openAudioDevice = false;
    o.startServer = false;
    return o;
}

// A session with a few small commands, enough to exercise the machinery.
struct Fixture {
    juce::ScopedJuceInitialiser_GUI init;
    Session session{quiet()};
    CommandContext context{session, session.document(), Actor::ai("Tester")};

    Fixture() {
        auto& r = session.commands();
        r.add({"song_rename", "Rename song", "重命名", "", CommandKind::edit,
               {required("name", schema::text("New name")), optional("times", schema::withDefault(schema::integer("", 1, 5), 1)), optional("track", schema::track())},
               false, false, false,
               [](CommandContext& c, const Args& a) -> CommandResult {
                   for (int i = 0; i < a.integer("times"); ++i)
                       if (auto e = c.doc.edit({"step"}, [&](Project& p) -> Result<void> { p.name += a.text("name"); return {}; }); !e) return e.error();
                   if (a.text("name") == "bad") return makeError("refused", "bad name");
                   return success({{"name", c.project().name}});
               }, {}});
        r.add({"track_add", "Add track", "添加轨道", "", CommandKind::edit, {}, false, false, true,
               [](CommandContext& c, const Args&) -> CommandResult {
                   auto id = c.doc.editWith<TrackId>({"Add"}, [](Project& p) -> Result<TrackId> {
                       Track t;
                       t.id = p.makeId<TrackId>();
                       p.tracks.emplace_back(t);
                       return t.id;
                   });
                   if (!id) return id.error();
                   return success({{"track", id->str()}});
               }, {}});
        r.add({"explode", "Explode", "", "", CommandKind::edit, {}, false, false, false,
               [](CommandContext& c, const Args&) -> CommandResult {
                   if (auto e = c.doc.edit({"x"}, [](Project& p) -> Result<void> { p.name = "half done"; return {}; }); !e) return e.error();
                   throw std::runtime_error("boom");
               }, {}});
        r.add({"later", "Later", "", "", CommandKind::file, {}, false, false, false, {},
               [](CommandContext&, const Args&, CommandDone done) { juce::MessageManager::callAsync([done] { done(success({{"ok", true}})); }); }});
    }

    CommandResult call(const std::string& name, Json params = Json::object()) { return session.commands().executeNow(context, name, std::move(params)); }
    void pump() const { juce::MessageManager::getInstance()->runDispatchLoopUntil(20); }
};

}  // namespace

TEST_CASE("parameters are validated with helpful messages") {
    Fixture f;
    CHECK(f.call("song_rename", {{"name", "A"}}));
    CHECK(f.session.document().project().name == "UntitledA");

    const auto missing = f.call("song_rename");
    REQUIRE_FALSE(missing);
    CHECK(missing.error().message.find("missing parameter \"name\"") != std::string::npos);

    const auto typo = f.call("song_rename", {{"nmae", "A"}});
    REQUIRE_FALSE(typo);
    CHECK(typo.error().hint == "Did you mean \"name\"?");
    const auto unlike = f.call("song_rename", {{"path", "A"}});
    REQUIRE_FALSE(unlike);
    CHECK(unlike.error().hint.find("Known parameters") == 0);           // no wild guesses

    const auto range = f.call("song_rename", {{"name", "A"}, {"times", 9}});
    REQUIRE_FALSE(range);
    CHECK(range.error().message.find("between 1 and 5") != std::string::npos);

    CHECK_FALSE(f.call("song_rename", {{"name", 5}}));
    CHECK_FALSE(f.call("song_rename", {{"name", "A"}, {"times", 1.5}}));
    CHECK(f.call("song_rename", {{"name", "A"}, {"times", "2"}}));       // numeric strings are fine
    CHECK(f.call("song_rename", {{"name", "A"}, {"times", nullptr}}));   // null means "not given"

    const auto wrongId = f.call("song_rename", {{"name", "A"}, {"track", "c12"}});
    REQUIRE_FALSE(wrongId);
    CHECK(wrongId.error().message.find("track id such as") != std::string::npos);

    const auto unknown = f.call("add_track");
    REQUIRE_FALSE(unknown);
    CHECK(unknown.error().hint.find("track_add") != std::string::npos);
}

TEST_CASE("nested schemas report the path of the problem") {
    Json value = {{"notes", Json::array({{{"pitch", 60}}, {{"pitch", "x"}}})}};
    const auto s = schema::object({required("notes", schema::list(schema::object({required("pitch", schema::integer("", 0, 127))}, ""), ""))}, "");
    const auto r = validateJson(value, s, {});
    REQUIRE_FALSE(r);
    CHECK(r.error().message.find("notes[1].pitch") == 0);

    Json either = {{"at", "9:1"}};
    const auto any = schema::object({required("at", schema::any({schema::number(""), schema::text("")}, ""))}, "");
    CHECK(validateJson(either, any, {}));
    either = {{"at", Json::array()}};
    CHECK_FALSE(validateJson(either, any, {}));
}

TEST_CASE("one command is one undo step and failures leave no trace") {
    Fixture f;
    auto& doc = f.session.document();
    REQUIRE(f.call("song_rename", {{"name", "x"}, {"times", 3}}));
    CHECK(doc.history().size() == 1);
    CHECK(doc.history()[0].label == "Rename song");
    CHECK(doc.history()[0].actor.name == "Tester");

    CHECK_FALSE(f.call("song_rename", {{"name", "bad"}}));
    CHECK(doc.project().name == "Untitledxxx");
    const auto thrown = f.call("explode");
    REQUIRE_FALSE(thrown);
    CHECK(thrown.error().code == "internal");
    CHECK(doc.project().name == "Untitledxxx");
    CHECK(doc.history().size() == 1);
    CHECK_FALSE(doc.inGroup());
}

TEST_CASE("asynchronous commands answer later") {
    Fixture f;
    bool done = false;
    f.session.commands().execute(f.context, "later", Json::object(), [&](CommandResult r) { done = r.ok(); });
    CHECK_FALSE(done);
    f.pump();
    CHECK(done);
    CHECK(f.call("later").error().code == "async_only");
}

TEST_CASE("AI calls are logged, and proposals stay apart until accepted") {
    Fixture f;
    auto& s = f.session;
    const auto ai = Actor::ai("Claude");
    std::string added;
    s.runAs(ai, {}, "track_add", Json::object(), [&](CommandResult r) { added = r->data["track"].get<std::string>(); });
    REQUIRE(s.activity().items().size() == 1);
    CHECK(s.activity().latest()->ok);
    CHECK(s.activity().latest()->client == "Claude");
    CHECK(s.activity().latest()->historyEntry == s.document().history().back().id);

    auto& p = s.proposals().begin("Second track", ai);
    s.runAs(ai, p.id, "track_add", Json::object(), [](CommandResult r) { CHECK(r); });
    CHECK(s.document().project().tracks.size() == 1);
    CHECK(p.doc->project().tracks.size() == 2);
    CHECK(s.proposals().pending() == &p);

    // The user goes on working before deciding.
    REQUIRE(s.document().edit({"User edit"}, [&](Project& q) -> Result<void> { q.editTrack(*TrackId::parse(added))->volumeDb = -6; return {}; }));
    REQUIRE(s.proposals().accept(p.id));
    CHECK(s.document().project().tracks.size() == 2);
    CHECK(s.document().project().findTrack(*TrackId::parse(added))->volumeDb == -6);
    CHECK(s.document().history().back().label == "Second track");
    CHECK_FALSE(s.proposals().accept(p.id));
    CHECK(s.proposals().pending() == nullptr);

    bool refused = false;
    s.runAs(ai, p.id, "track_add", Json::object(), [&](CommandResult r) { refused = !r; });
    CHECK(refused);
}

TEST_CASE("songs are saved and opened, also with Chinese names") {
    Fixture f;
    const auto dir = juce::File::createTempFile("bitlody-test");
    REQUIRE(dir.createDirectory());
    const auto file = dir.getChildFile(juce::String::fromUTF8("夏夜 电波.bitlody"));
    REQUIRE(f.call("track_add"));
    CHECK(f.session.document().isModified());
    REQUIRE(f.session.saveSong(file));
    CHECK_FALSE(f.session.document().isModified());
    CHECK(f.session.document().project().name == "夏夜 电波");
    f.session.newSong();
    CHECK(f.session.document().project().tracks.empty());
    REQUIRE(f.session.openSong(file));
    CHECK(f.session.document().project().tracks.size() == 1);
    CHECK(f.session.songFile() == file);
    CHECK(f.session.recentSongs().size() == 1);
    CHECK(f.session.openSong(dir.getChildFile("nothing.bitlody")).error().code == "not_found");
    file.replaceWithText("{ broken");
    CHECK_FALSE(f.session.openSong(file));
    CHECK(f.session.document().project().tracks.size() == 1);      // a failed open changes nothing
    dir.deleteRecursively();
}

TEST_CASE("the selection forgets deleted objects") {
    Fixture f;
    REQUIRE(f.call("track_add"));
    const TrackId id = f.session.document().project().tracks[0]->id;
    f.session.editor().track = id;
    int notified = 0;
    const auto c = f.session.editor().changed.connect([&] { ++notified; });
    REQUIRE(f.session.document().undo());
    CHECK_FALSE(f.session.editor().track);
    CHECK(notified == 1);
}

TEST_CASE("server threads reach the message thread safely") {
    Fixture f;
    std::atomic<int> state{0};
    std::thread worker([&] { state = Session::callOnMessageThread([&] { state = 1; }, 2000) ? 2 : -1; });
    while (state != 2 && state != -1) f.pump();
    worker.join();
    CHECK(state == 2);

    // Nobody runs the loop: the call must give up, and the function must not run later.
    bool ran = false;
    std::thread late([&] { state = Session::callOnMessageThread([&] { ran = true; }, 30) ? 3 : 4; });
    late.join();
    CHECK(state == 4);
    f.pump();
    CHECK_FALSE(ran);
}

TEST_CASE("settings survive a restart") {
    const auto file = juce::File::createTempFile(".json");
    {
        Settings s(file);
        CHECK(s.get("ui.zoom", 1.0) == 1.0);
        s.set("ui.zoom", 1.25);
        s.set("name", "测试");
    }
    Settings again(file);
    CHECK(again.get("ui.zoom", 1.0) == 1.25);
    CHECK(again.get("name", std::string()) == "测试");
    CHECK(again.get("name", 5) == 5);       // wrong type: fallback
    file.deleteFile();
}
