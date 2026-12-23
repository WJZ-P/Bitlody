// Undo between several hands: turns, reverting in the middle, checkpoints, and what an AI is told about it.
#include "Support.h"

#include "api/server/HistoryTools.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::test;

namespace {

double volumeOf(App& app, const std::string& name) {
    for (const auto& t : app.song().project().tracks)
        if (t->name == name) return t->volumeDb;
    return 999.0;
}
std::string idOf(App& app, const std::string& name) {
    for (const auto& t : app.song().project().tracks)
        if (t->name == name) return t->id.str();
    return {};
}
CommandResult volume(App& app, const std::string& name, double db, const std::string& client = "Claude") { return app.ai("track_volume", {{"track", idOf(app, name)}, {"db", db}}, client); }
CommandResult history(App& app, Json params, const std::string& client = "Claude") { return app.ai("history", std::move(params), client); }
std::string newest(App& app) { return "h" + std::to_string(app.song().history().back().id); }
bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

}  // namespace

TEST_CASE("History: an AI takes back its own edits, never the user's", "[history]") {
    App app;
    REQUIRE(app.ai("track_add", {{"name", "Bass"}}));
    REQUIRE(volume(app, "Bass", -6));
    REQUIRE(app.user("track_add", {{"name", "Mine"}}));
    REQUIRE(app.user("track_volume", {{"track", idOf(app, "Mine")}, {"db", -2}}));

    const auto first = history(app, {{"action", "undo"}});
    REQUIRE(first);
    CHECK(contains(first->text, "took back"));
    CHECK(contains(first->text, "Change volume"));
    CHECK(volumeOf(app, "Bass") == 0.0);
    CHECK(volumeOf(app, "Mine") == -2.0);
    const auto second = history(app, {{"action", "undo"}});
    REQUIRE(second);
    CHECK(app.trackNames() == std::vector<std::string>{"Mine"});
    CHECK(volumeOf(app, "Mine") == -2.0);
    const auto third = history(app, {{"action", "undo"}});
    REQUIRE_FALSE(third);
    CHECK(contains(third.error().message, "Nothing was changed"));
    CHECK(contains(third.error().hint, "revert"));

    // And back again
    REQUIRE(history(app, {{"action", "redo"}}));
    CHECK(app.trackNames().size() == 2);
    CHECK(volumeOf(app, "Bass") == 0.0);
    CHECK(volumeOf(app, "Mine") == -2.0);
}

TEST_CASE("History: undo and redo as long as nobody else edits", "[history]") {
    App app;
    REQUIRE(app.ai("track_add", {{"name", "Bass"}}));
    REQUIRE(volume(app, "Bass", -6));
    REQUIRE(volume(app, "Bass", -9));
    const auto entries = app.song().history().size();
    REQUIRE(history(app, {{"action", "undo"}, {"count", 2}}));
    CHECK(volumeOf(app, "Bass") == 0.0);
    CHECK(app.song().history().size() == entries);      // plain undo, no new entries
    CHECK(app.song().canRedo());
    REQUIRE(history(app, {{"action", "redo"}}));
    CHECK(volumeOf(app, "Bass") != 0.0);
    while (app.song().canRedo()) REQUIRE(history(app, {{"action", "redo"}}));
    CHECK(volumeOf(app, "Bass") == -9.0);
    CHECK_FALSE(history(app, {{"action", "redo"}}));
}

TEST_CASE("History: revert one edit and keep what came later", "[history]") {
    App app;
    REQUIRE(app.ai("track_add", {{"name", "Lead"}}));
    const std::string lead = idOf(app, "Lead");
    REQUIRE(app.ai("track_rename", {{"track", lead}, {"name", "Solo"}}));
    const std::string rename = newest(app);
    REQUIRE(app.user("track_volume", {{"track", lead}, {"db", -4}}));       // the same track, another property
    REQUIRE(app.user("track_add", {{"name", "Pad"}}));

    const auto r = history(app, {{"action", "revert"}, {"id", rename}});
    REQUIRE(r);
    INFO(r->text);
    CHECK(app.trackNames() == std::vector<std::string>{"Lead", "Pad"});
    CHECK(volumeOf(app, "Lead") == -4.0);
    CHECK(contains(r->text, rename + " \"Rename track\""));
    CHECK(contains(r->text, "Later edits stay"));

    const auto again = history(app, {{"action", "revert"}, {"id", rename}});
    REQUIRE_FALSE(again);
    CHECK(contains(again.error().message, "already taken back"));

    // The revert is an edit like any other: the user can undo it
    REQUIRE(app.user("edit_undo"));
    CHECK(app.trackNames() == std::vector<std::string>{"Solo", "Pad"});
    const auto third = history(app, {{"action", "revert"}, {"id", rename}});
    CHECK(third);
    CHECK(app.trackNames().front() == "Lead");
}

TEST_CASE("History: what was changed again later is kept, and said", "[history]") {
    App app;
    REQUIRE(app.ai("track_add", {{"name", "Lead"}}));
    REQUIRE(volume(app, "Lead", -6));
    const std::string edit = newest(app);
    REQUIRE(app.user("track_volume", {{"track", idOf(app, "Lead")}, {"db", -3}}));
    const auto r = history(app, {{"action", "revert"}, {"id", edit}});
    CHECK(volumeOf(app, "Lead") == -3.0);       // the user has the last word
    REQUIRE_FALSE(r);
    CHECK(contains(r.error().message, "later edits have replaced it"));
    CHECK(app.song().history().size() == 3);
}

TEST_CASE("History: ids that do not fit", "[history]") {
    App app;
    CHECK(contains(history(app, {{"action", "revert"}}).error().message, "\"id\""));
    CHECK(contains(history(app, {{"action", "revert"}, {"id", "h7"}}).error().message, "no history entry h7"));
    CHECK(contains(history(app, {{"action", "revert"}, {"id", "u7"}}).error().message, "no turn u7"));
    for (const char* id : {"x1", "h", "h1x", "7", "h-1", "h99999999999999999999999"}) CHECK_FALSE(history(app, {{"action", "revert"}, {"id", id}}));
    CHECK_FALSE(history(app, {{"action", "bogus"}}));
    REQUIRE(app.ai("track_add", {{"name", "A"}}));
    const std::string id = newest(app);
    REQUIRE(app.user("edit_undo"));
    CHECK(contains(history(app, {{"action", "revert"}, {"id", id}}).error().message, "undone at the moment"));
}

TEST_CASE("History: a turn is one step for the user", "[history][turn]") {
    App app;
    REQUIRE(app.user("track_add", {{"name", "Mine"}}));
    const auto begun = history(app, {{"action", "begin"}, {"name", "a band"}});
    REQUIRE(begun);
    CHECK(begun->data["turn"] == "u1");
    for (const char* name : {"Drums", "Bass", "Lead"}) REQUIRE(app.ai("track_add", {{"name", name}}));
    REQUIRE(app.user("track_volume", {{"track", idOf(app, "Mine")}, {"db", -5}}));
    REQUIRE(app.ai("track_add", {{"name", "Pad"}}));
    REQUIRE(app.ai("track_add", {{"name", "Other"}}, "Codex"));         // somebody else, not part of it
    const auto ended = history(app, {{"action", "end"}});
    REQUIRE(ended);
    CHECK(ended->data["edits"] == 4);
    REQUIRE(app.ai("track_add", {{"name", "After"}}));

    SECTION("taken back as a whole, whatever came in between") {
        const auto r = history(app, {{"action", "revert"}, {"id", "u1"}});
        REQUIRE(r);
        CHECK(app.trackNames() == std::vector<std::string>{"Mine", "Other", "After"});
        CHECK(volumeOf(app, "Mine") == -5.0);
        CHECK(contains(history(app, {{"action", "revert"}, {"id", "u1"}}).error().message, "no edit that is still in the song"));
    }
    SECTION("listed") {
        const auto list = history(app, Json::object());
        REQUIRE(list);
        INFO(list->text);
        CHECK(contains(list->text, "you in u1: Add track"));
        CHECK(contains(list->text, "the user: Change volume"));
        CHECK(contains(list->text, "Codex: Add track"));
        CHECK(contains(list->text, "turn u1 \"a band\" by you"));
        CHECK(list->data["entries"].size() == 8);
        CHECK(list->data["entries"][0]["state"] == "applied");
    }
    SECTION("step by step with the undo button") {
        const auto undo = [&] { return app.user("edit_undo")->data["label"].get<std::string>(); };
        undo();     // After
        undo();     // Other
        CHECK(app.trackNames() == std::vector<std::string>{"Mine", "Drums", "Bass", "Lead", "Pad"});
        CHECK(undo() == "a band");
        CHECK(app.trackNames().size() == 4);
        undo();     // the user's own edit
        CHECK(undo() == "a band");
        CHECK(app.trackNames() == std::vector<std::string>{"Mine"});
        REQUIRE(app.user("edit_redo"));
        CHECK(app.trackNames().size() == 4);
    }
    CHECK_FALSE(history(app, {{"action", "end"}}));
}

TEST_CASE("History: quick edits of an AI without a turn are one step too", "[history][turn]") {
    App app;
    REQUIRE(app.user("track_add", {{"name", "Mine"}}));
    for (const char* name : {"A", "B", "C"}) REQUIRE(app.ai("track_add", {{"name", name}}));
    const auto undone = app.user("edit_undo");
    REQUIRE(undone);
    CHECK(undone->data["label"] == "Add track and 2 more");
    CHECK(undone->data["by"] == "Claude");
    CHECK(app.trackNames() == std::vector<std::string>{"Mine"});
    REQUIRE(app.user("edit_redo"));
    CHECK(app.trackNames().size() == 4);
    REQUIRE(app.user("edit_undo"));
    REQUIRE(app.user("edit_undo"));             // the user's edits stay single steps
    CHECK(app.trackNames().empty());
    const auto nothing = app.user("edit_undo");
    REQUIRE(nothing);                           // pressing the key once more is no mistake
    CHECK(nothing->data["done"] == false);
}

TEST_CASE("History: a new turn closes the old one, empty ones vanish", "[history][turn]") {
    App app;
    REQUIRE(history(app, {{"action", "begin"}, {"name", "one"}}));
    REQUIRE(app.ai("track_add", {{"name", "A"}}));
    REQUIRE(history(app, {{"action", "begin"}, {"name", "two"}}));
    REQUIRE(history(app, {{"action", "begin"}, {"name", "three"}}));
    REQUIRE(app.ai("track_add", {{"name", "B"}}));
    const auto list = history(app, Json::object());
    REQUIRE(list->data["turns"].size() == 2);
    CHECK(list->data["turns"][0]["label"] == "one");
    CHECK(list->data["turns"][0]["open"] == false);
    CHECK(list->data["turns"][1]["label"] == "three");
    REQUIRE(app.user("edit_undo"));
    CHECK(app.trackNames() == std::vector<std::string>{"A"});
}

TEST_CASE("History: checkpoints", "[history][checkpoint]") {
    App app;
    CHECK(contains(history(app, {{"action", "restore"}}).error().message, "no checkpoint yet"));
    REQUIRE(app.ai("track_add", {{"name", "Bass"}}));
    REQUIRE(history(app, {{"action", "checkpoint"}, {"name", "good"}}));
    REQUIRE(volume(app, "Bass", -20));
    REQUIRE(app.ai("track_add", {{"name", "Noise"}}));
    REQUIRE(app.user("track_add", {{"name", "Mine"}}));
    CHECK(contains(history(app, {{"action", "restore"}, {"name", "best"}}).error().hint, "\"good\""));

    const auto r = history(app, {{"action", "restore"}, {"name", "good"}});
    REQUIRE(r);
    CHECK(app.trackNames() == std::vector<std::string>{"Bass", "Mine"});        // the user's track stays
    CHECK(volumeOf(app, "Bass") == 0.0);
    CHECK(contains(r->text, "was kept"));
    CHECK(contains(history(app, {{"action", "restore"}}).error().message, "already as it was"));
    REQUIRE(app.user("edit_undo"));             // can be undone like everything else
    CHECK(app.trackNames().size() == 3);
}

TEST_CASE("An AI hears what happened in the meantime", "[history][news]") {
    App app;
    REQUIRE(app.ai("track_add", {{"name", "Bass"}}));
    REQUIRE(app.user("track_volume", {{"track", idOf(app, "Bass")}, {"db", -3}}));
    REQUIRE(app.user("track_volume", {{"track", idOf(app, "Bass")}, {"db", -4}}));
    REQUIRE(app.ai("track_add", {{"name", "Pad"}}, "Codex"));
    const auto read = app.ai("song_read");
    REQUIRE(read);
    REQUIRE(read->warnings.size() == 1);
    CHECK(read->warnings[0] == "The song has changed since your last call. the user: Change volume x2; Codex: Add track.");
    CHECK(app.ai("song_read")->warnings.empty());       // told once
    CHECK(app.ai("song_read", {}, "Newcomer")->warnings.empty());       // nothing to compare with

    REQUIRE(app.ai("track_add", {{"name", "Lead"}}));
    CHECK(app.ai("song_read")->warnings.empty());       // its own edits are no news
    REQUIRE(app.user("edit_undo"));
    const auto undone = app.ai("song_read");
    REQUIRE(undone->warnings.size() == 1);
    CHECK(undone->warnings[0] == "The user undid your edit \"Add track\".");
    CHECK(app.ai("song_read", {}, "Codex")->warnings.empty());          // what came and went again is no news

    // An edit that fails rolls back, which looks like an undo from outside
    CHECK_FALSE(app.ai("half_done", {}, "Codex"));
    CHECK(app.ai("song_read", {}, "Codex")->warnings.empty());
    // News that arrive with an error are not lost
    REQUIRE(app.user("track_add", {{"name", "Mine"}}));
    const auto failed = app.ai("half_done", {}, "Codex");
    REQUIRE_FALSE(failed);
    CHECK(contains(failed.error().hint, "the user: Add track."));
}

TEST_CASE("Another song: the next edit is stopped once", "[history][news]") {
    App app;
    REQUIRE(app.ai("track_add", {{"name", "Bass"}}));
    REQUIRE(history(app, {{"action", "checkpoint"}, {"name", "old song"}}));
    app.session().newSong();
    const auto stopped = app.ai("track_add", {{"name", "Lead"}});
    REQUIRE_FALSE(stopped);
    CHECK(stopped.error().code == "interrupted");
    CHECK(contains(stopped.error().message, "Another song"));
    CHECK(app.trackNames().empty());
    CHECK(app.ai("track_add", {{"name", "Lead"}}));
    CHECK_FALSE(history(app, {{"action", "restore"}, {"name", "old song"}}));
    // Reading counts as having heard it
    app.session().newSong();
    const auto read = app.ai("song_read");
    REQUIRE(read->warnings.size() == 1);
    CHECK(contains(read->warnings[0], "Another song"));
    CHECK(app.ai("track_add", {{"name", "Lead"}}));
}

TEST_CASE("Activity: take back what one call did", "[activity]") {
    App app;
    REQUIRE(app.ai("track_add", {{"name", "Bass"}}));
    REQUIRE(app.ai("track_rename", {{"track", idOf(app, "Bass")}, {"name", "Sub"}}));
    const auto rename = app.session().activity().latest()->id;
    REQUIRE(app.user("track_add", {{"name", "Mine"}}));
    REQUIRE(app.ai("song_read"));
    const auto read = app.session().activity().latest()->id;

    REQUIRE(app.user("activity_revert", {{"id", rename}}));
    CHECK(app.trackNames() == std::vector<std::string>{"Bass", "Mine"});
    CHECK(contains(app.user("activity_revert", {{"id", rename}}).error().message, "taken back already"));
    CHECK(contains(app.user("activity_revert", {{"id", read}}).error().message, "has not changed the song"));
    CHECK_FALSE(app.user("activity_revert", {{"id", 9999}}));
    CHECK_FALSE(app.user("activity_revert"));

    REQUIRE(history(app, {{"action", "begin"}, {"name", "pads"}}));
    REQUIRE(app.ai("track_add", {{"name", "P1"}}));
    REQUIRE(app.user("track_volume", {{"track", idOf(app, "Mine")}, {"db", -7}}));
    REQUIRE(app.ai("track_add", {{"name", "P2"}}));
    REQUIRE(history(app, {{"action", "end"}}));
    REQUIRE(app.user("activity_revert", {{"client", "Claude"}}));
    CHECK(volumeOf(app, "Mine") == -7.0);
    CHECK_FALSE(app.user("activity_revert", {{"client", "Nobody"}}));

    const auto list = app.user("activity_list", {{"limit", 3}});
    REQUIRE(list);
    CHECK(list->data["activities"].size() == 3);
    CHECK(app.user("activity_list", {{"client", "Nobody"}})->data["activities"].empty());
}

TEST_CASE("While the user drags something, the edits of an AI wait", "[history][hand]") {
    App app;
    REQUIRE(app.user("track_add", {{"name", "Bass"}}));
    Document& song = app.song();
    const auto drag = [&](double db) {
        REQUIRE(song.edit({"Volume", Actor::user()}, [&](Project& p) -> Result<void> {
            p.editTrack(p.tracks.front()->id)->volumeDb = db;
            return {};
        }));
    };
    std::vector<std::string> answers;
    const auto ask = [&](const std::string& name, Json params) {
        runForAi(app.session(), Actor::ai("Claude"), name, std::move(params), [&answers, name](CommandResult r) { answers.push_back(r ? name : r.error().code); });
    };

    song.beginGroup({"Volume", Actor::user()});
    drag(-3.0);
    ask("track_add", {{"name", "Lead"}});
    ask("song_read", Json::object());                       // reading is always possible
    pump(120);
    CHECK(answers == std::vector<std::string>{"song_read"});
    CHECK(app.trackNames() == std::vector<std::string>{"Bass"});

    SECTION("the drag is taken back") {
        song.cancelGroup();
        CHECK(volumeOf(app, "Bass") == 0.0);
    }
    SECTION("the drag ends") {
        drag(-6.0);
        song.endGroup();
        CHECK(volumeOf(app, "Bass") == -6.0);
    }
    const double volume = volumeOf(app, "Bass");
    REQUIRE(pumpUntil([&] { return answers.size() == 2; }));
    CHECK(answers.back() == "track_add");
    CHECK(app.trackNames() == std::vector<std::string>{"Bass", "Lead"});
    CHECK(volumeOf(app, "Bass") == volume);
    CHECK(song.history().back().actor.isAi());              // a step of its own
}
