// The assistant with a model whose answers are written down: turns, permission, proposals, stopping.
#include "assistant/Fakes.h"
#include "core/Edit.h"

#include <catch_amalgamated.hpp>

#include <atomic>
#include <memory>
#include <optional>
#include <string>

using namespace bitlody;
using namespace bitlody::assistant;

namespace {

SessionOptions quiet() {
    SessionOptions o;
    o.openAudioDevice = false;
    o.startServer = false;
    return o;
}

struct Rig {
    juce::ScopedJuceInitialiser_GUI init;
    std::unique_ptr<Session> session = createSession(quiet());
    std::shared_ptr<Script> script = std::make_shared<Script>();
    Assistant ai{*session, withScript(script)};

    const Project& song() { return session->document().project(); }
    Document& doc() { return session->document(); }
    TrackId addTrack(const char* name) {
        const auto r = session->run("track_add", {{"name", name}});
        REQUIRE(r);
        return *TrackId::parse(r->data.at("track").get<std::string>());
    }
    ClipId addClip(TrackId track, int bar, int bars = 2) {
        const auto r = session->run("clip_add", {{"track", track.str()}, {"at", bar}, {"length", std::to_string(bars) + " bars"}});
        REQUIRE(r);
        return *ClipId::parse(r->data.at("clip").get<std::string>());
    }
    void finish() { REQUIRE(waitUntil([&] { return !ai.isBusy(); })); }
    void ask(const std::string& text) {
        ai.send(text);
        finish();
    }
    const Entry& last() { return ai.conversation().entries.back(); }
    // What the model got to read in message `index` of the last request; negative: from the end.
    std::string told(int index = -1) {
        const Json& messages = script->requests.back().messages;
        const Json& m = messages.at(static_cast<std::size_t>(index < 0 ? static_cast<int>(messages.size()) + index : index));
        return dump(m);
    }
};

Json renaming(const char* track, const char* name) { return {{"ops", Json::array({Json{{"op", "set"}, {"track", track}, {"name", name}}})}}; }
Json removeTracks(const Json& tracks) { return {{"ops", Json::array({Json{{"op", "remove"}, {"track", tracks}}})}}; }

}  // namespace

TEST_CASE("a question is answered and nothing changes") {
    Rig r;
    const auto revision = r.doc().history().size();
    auto& answer = r.script->say("It is in ");
    answer.text.push_back("**A minor**.");
    r.ai.send("Which key is this?");
    CHECK(r.ai.isBusy());
    r.finish();
    REQUIRE(r.ai.conversation().entries.size() == 2);
    CHECK(r.ai.conversation().entries[0].text == "Which key is this?");
    CHECK(r.last().kind == Entry::Kind::reply);
    CHECK(r.last().text == "It is in **A minor**.");
    CHECK(r.doc().history().size() == revision);
    CHECK(r.ai.conversation().title == "Which key is this?");
    const Turn& turn = r.ai.conversation().turns.back();
    CHECK(turn.step.empty());
    CHECK(turn.priced);
    CHECK(turn.dollars == Catch::Approx(1000 * 4e-6 + 100 * 20e-6));
    // The model gets the instructions, the tools and the context.
    const ModelRequest& q = r.script->requests.back();
    CHECK(q.system.find("notes_write") != std::string::npos);
    CHECK(q.tools.size() > 15);
    CHECK(r.told().find("<context>") != std::string::npos);
}

TEST_CASE("everything the assistant does for one request is one undo step") {
    Rig r;
    const TrackId a = r.addTrack("Lead"), b = r.addTrack("Bass");
    r.script->call("track_edit", renaming("Lead", "Melody"));
    auto& second = r.script->call("track_edit", renaming("Bass", "Low"));
    second.calls.push_back({"x", "song_read", Json::object(), {}});
    r.script->say("Done.");
    r.ask("Better names please");
    CHECK(r.song().findTrack(a)->name == "Melody");
    CHECK(r.song().findTrack(b)->name == "Low");
    CHECK(r.doc().history().back().actor == Actor::ai("Assistant"));
    const Turn& turn = r.ai.conversation().turns.back();
    CHECK(turn.edits == 2);
    CHECK_FALSE(turn.step.empty());
    CHECK(turn.usage.input == 3000);

    REQUIRE(r.session->run("edit_undo"));
    CHECK(r.song().findTrack(a)->name == "Lead");
    CHECK(r.song().findTrack(b)->name == "Bass");
    REQUIRE(r.session->run("edit_redo"));

    // Work of the user stays when the turn is taken back later.
    REQUIRE(r.session->run("track_set", {{"track", a.str()}, {"pan", "20L"}}));
    REQUIRE(r.ai.canRevert(r.ai.conversation().turns.back()));
    r.ai.revert(0);
    CHECK(r.song().findTrack(a)->name == "Lead");
    CHECK(r.song().findTrack(b)->name == "Bass");
    CHECK(r.song().findTrack(a)->pan == Catch::Approx(-0.2));
    CHECK_FALSE(r.ai.canRevert(r.ai.conversation().turns.back()));

    // The answers of the tools went back in one message, in the order of the calls.
    const Json& messages = r.script->requests.back().messages;
    const Json& results = messages.back().at("content");
    REQUIRE(results.size() == 2);
    CHECK(results[1].at("tool_use_id") == "x");
    CHECK_FALSE(results[0].contains("is_error"));
}

TEST_CASE("tools that fail tell the model why") {
    Rig r;
    r.script->call("track_edit", renaming("Nobody", "X"));
    r.script->call("no_such_tool", Json::object());
    r.script->call("track_edit", {{"INVALID_JSON", "{\"ops\":[{"}});
    r.script->say("Sorry.");
    r.ask("Do something");
    const Json& messages = r.script->requests.back().messages;
    int failures = 0;
    for (const auto& m : messages)
        for (const auto& block : m.at("content"))
            if (block.value("is_error", false)) ++failures;
    CHECK(failures == 3);
    CHECK(r.ai.conversation().entries[1].kind == Entry::Kind::action);
    CHECK_FALSE(r.ai.conversation().entries[1].ok);
}

TEST_CASE("dangerous things are asked first") {
    Rig r;
    const TrackId a = r.addTrack("Lead"), b = r.addTrack("Bass"), empty = r.addTrack("Empty");
    r.addClip(a, 1);
    r.addClip(b, 1);

    SECTION("no means no") {
        r.script->call("track_edit", removeTracks("Lead"));
        r.script->say("All right, it stays.");
        r.ai.send("Remove the lead");
        REQUIRE(waitUntil([&] { return r.ai.question() != nullptr; }));
        CHECK(r.ai.phase() == Phase::asking);
        CHECK(r.ai.question()->danger);
        CHECK(r.ai.question()->title.en.find("Lead") != std::string::npos);
        CHECK(r.ai.question()->title.zh.find("Lead") != std::string::npos);
        CHECK(r.song().findTrack(a) != nullptr);
        r.ai.answer(Consent::no);
        r.finish();
        CHECK(r.song().findTrack(a) != nullptr);
        CHECK(r.told().find("said no") != std::string::npos);
        CHECK(r.ai.conversation().turns.back().step.empty());
    }
    SECTION("yes deletes all of them, in one step") {
        r.script->call("track_edit", removeTracks(Json::array({Json("Lead"), Json("Bass")})));
        r.script->say("Gone.");
        r.ai.send("Remove lead and bass");
        REQUIRE(waitUntil([&] { return r.ai.question() != nullptr; }));
        r.ai.answer(Consent::once);
        r.finish();
        CHECK(r.song().findTrack(a) == nullptr);
        CHECK(r.song().findTrack(b) == nullptr);
        CHECK(r.ai.conversation().turns.back().edits == 1);
        // The refusals on the way there are nobody's business.
        int seen = 0;
        for (const auto& item : r.session->activity().items())
            if (!r.ai.isInternal(item.id)) {
                ++seen;
                CHECK(item.ok);
            }
        CHECK(seen == 1);
        REQUIRE(r.doc().undo());
        CHECK(r.song().findTrack(a) != nullptr);
        CHECK(r.song().findTrack(b) != nullptr);
    }
    SECTION("empty tracks are no loss") {
        r.script->call("track_edit", removeTracks(empty.str()));
        r.script->say("Gone.");
        r.ask("Remove the empty one");
        CHECK(r.song().findTrack(empty) == nullptr);
    }
    SECTION("the tempo of the whole song, once and for all") {
        const auto tempo = [](int bpm) { return Json{{"ops", Json::array({Json{{"op", "tempo"}, {"bpm", bpm}, {"at", "1"}}})}}; };
        r.script->call("song_edit", tempo(140));
        r.script->call("song_edit", tempo(150));
        r.script->say("Faster.");
        r.ai.send("Faster");
        REQUIRE(waitUntil([&] { return r.ai.question() != nullptr; }));
        CHECK(r.ai.question()->title.en.find("140") != std::string::npos);
        r.ai.answer(Consent::always);
        r.finish();
        CHECK(r.song().tempo.front().bpm == 150.0);
    }
    SECTION("stopping while a question is open") {
        r.script->call("track_edit", removeTracks("Lead"));
        r.ai.send("Remove the lead");
        REQUIRE(waitUntil([&] { return r.ai.question() != nullptr; }));
        r.ai.stop();
        CHECK(r.ai.question() == nullptr);
        CHECK_FALSE(r.ai.isBusy());
        CHECK(r.song().findTrack(a) != nullptr);
        CHECK(r.last().code == "stopped");
        // The next request has an answer for the call that never ran.
        r.script->say("Hello.");
        r.ask("Never mind");
        const Json& messages = r.script->requests.back().messages;
        REQUIRE(messages.size() == 4);
        CHECK(messages[2].at("content")[0].at("type") == "tool_result");
        CHECK(dump(messages[3]).find("has stopped your last answer") != std::string::npos);
    }
}

TEST_CASE("asking each time") {
    Rig r;
    const TrackId a = r.addTrack("Lead");
    r.ai.setMode(Mode::ask);
    r.script->call("song_read", Json::object());                // reading needs no permission
    r.script->call("track_edit", renaming("Lead", "One"));
    r.script->call("track_edit", renaming("One", "Two"));
    r.script->say("Done.");
    r.ai.send("Rename it");
    REQUIRE(waitUntil([&] { return r.ai.question() != nullptr; }));
    CHECK(r.song().findTrack(a)->name == "Lead");
    CHECK_FALSE(r.ai.question()->danger);
    CHECK(r.ai.question()->title.en.find("Lead") != std::string::npos);
    r.ai.answer(Consent::once);
    REQUIRE(waitUntil([&] { return r.ai.question() != nullptr; }));
    CHECK(r.song().findTrack(a)->name == "One");
    r.ai.answer(Consent::always);
    r.finish();
    CHECK(r.song().findTrack(a)->name == "Two");
    // The mode belongs to the song, and is no undo step.
    CHECK(r.ai.mode() == Mode::ask);
    r.session->newSong();
    CHECK(r.ai.mode() == Mode::direct);
}

TEST_CASE("in proposal mode the song stays as it is until the user accepts") {
    Rig r;
    const TrackId a = r.addTrack("Lead");
    r.addClip(a, 1);
    r.ai.setMode(Mode::propose);
    r.script->call("track_edit", renaming("Lead", "Melody"));
    r.script->say("Have a look.");
    r.ask("A better name");
    CHECK(r.song().findTrack(a)->name == "Lead");
    const Turn first = r.ai.conversation().turns.back();
    CHECK(first.step.empty());
    REQUIRE_FALSE(first.proposal.empty());
    const Proposal* p = r.session->proposals().find(first.proposal);
    REQUIRE(p);
    CHECK(p->state == Proposal::State::ready);
    CHECK(p->title == "A better name");

    // "A bit different" goes on with the same proposal. Deleting in it needs no question.
    r.script->call("track_edit", renaming("Melody", "Tune"));
    r.script->call("track_edit", removeTracks("Tune"));
    r.script->say("Now it is gone.");
    r.ask("No, take it out");
    CHECK(r.ai.conversation().turns.back().proposal == first.proposal);
    CHECK(r.session->proposals().all().size() == 1);
    REQUIRE(r.session->run("proposal_accept", {{"id", first.proposal}}));
    CHECK(r.song().findTrack(a) == nullptr);
    REQUIRE(r.session->run("edit_undo"));
    CHECK(r.song().findTrack(a) != nullptr);

    // A question in this mode makes no empty proposal.
    r.script->say("It is fine.");
    r.ask("How is it?");
    CHECK(r.session->proposals().all().size() == 1);
}

TEST_CASE("a proposal that the user agrees to is accepted by the user") {
    Rig r;
    const TrackId a = r.addTrack("Lead");
    r.ai.setMode(Mode::propose);
    r.script->call("track_edit", renaming("Lead", "Melody"));
    r.script->say("Have a look.");
    r.ask("A better name");
    // As the window does it when AIs may only make proposals.
    for (const auto& c : r.session->commands().all())
        if (c->name == "proposal_accept") c->run = [run = c->run](CommandContext& context, const Args& args) -> CommandResult { return context.actor.isAi() ? CommandResult(makeError("not_allowed", "Only the user decides.")) : run(context, args); };
    r.script->call("proposal_accept", Json::object());
    r.script->say("It is in.");
    r.ai.send("Yes, take it");
    REQUIRE(waitUntil([&] { return r.ai.question() != nullptr; }));
    CHECK(r.song().findTrack(a)->name == "Lead");
    r.ai.answer(Consent::once);
    r.finish();
    CHECK(r.song().findTrack(a)->name == "Melody");
    CHECK(r.session->proposals().pending() == nullptr);
    CHECK(r.last().text == "It is in.");
}

TEST_CASE("stopping in the middle of an answer keeps what was said") {
    Rig r;
    auto& answer = r.script->say("First I will");
    answer.hangs = true;
    r.ai.send("Go");
    REQUIRE(waitUntil([&] { return r.ai.conversation().entries.size() == 2; }));
    CHECK(r.ai.phase() == Phase::writing);
    r.ai.stop();
    CHECK_FALSE(r.ai.isBusy());
    CHECK(r.script->stops == 1);
    r.script->say("Yes?");
    r.ask("Again");
    const Json& messages = r.script->requests.back().messages;
    REQUIRE(messages.size() == 3);
    CHECK(messages[1].at("role") == "assistant");
    CHECK(messages[1].at("content")[0].at("text") == "First I will");
}

TEST_CASE("what the user writes meanwhile is read with the next tool result") {
    Rig r;
    const TrackId a = r.addTrack("Lead");
    r.addClip(a, 1);
    r.script->call("track_edit", removeTracks("Lead"));
    r.script->say("I kept it.");
    r.ai.send("Remove it");
    REQUIRE(waitUntil([&] { return r.ai.question() != nullptr; }));
    r.ai.send("Wait, keep it");
    CHECK(r.last().waiting);
    r.ai.answer(Consent::no);
    r.finish();
    CHECK(r.ai.conversation().turns.size() == 1);
    CHECK(r.told().find("Wait, keep it") != std::string::npos);
    CHECK_FALSE(r.ai.conversation().entries[2].waiting);

    // Without a tool it becomes the next request.
    auto& slow = r.script->say("One");
    slow.text.push_back(" two");
    r.script->say("Three");
    r.ai.send("Count");
    r.ai.send("Go on");
    r.finish();
    CHECK(r.ai.conversation().turns.size() == 3);
    CHECK(r.last().text == "Three");
}

TEST_CASE("problems are told and can be tried again") {
    Rig r;
    r.script->fail("busy", "Overloaded");
    r.ask("Hello");
    CHECK(r.last().kind == Entry::Kind::notice);
    CHECK(r.last().code == "busy");
    CHECK(r.last().text == "Overloaded");
    REQUIRE(r.last().canRetry);
    r.script->say("Hello!");
    r.ai.retry();
    r.finish();
    CHECK(r.last().text == "Hello!");
    CHECK(r.script->requests.back().messages.size() == 1);      // the same request, not twice

    // A declined request must not be repeated with every later one.
    auto& refused = r.script->say("");
    refused.stop = ModelReply::Stop::refused;
    r.ask("Something bad");
    CHECK(r.last().code == "refused");
    r.script->say("Sure.");
    r.ask("Something good");
    CHECK(dump(r.script->requests.back().messages).find("Something bad") == std::string::npos);
}

TEST_CASE("edits wait while the user drags something") {
    Rig r;
    const TrackId a = r.addTrack("Lead");
    bool dragging = true;
    int asked = 0;
    r.ai.userIsBusy = [&] {
        ++asked;
        return dragging;
    };
    r.script->call("track_edit", renaming("Lead", "Melody"));
    r.script->say("Done.");
    r.ai.send("Rename it");
    REQUIRE(waitUntil([&] { return asked > 3; }));
    CHECK(r.song().findTrack(a)->name == "Lead");
    dragging = false;
    r.finish();
    CHECK(r.song().findTrack(a)->name == "Melody");
}

TEST_CASE("a program that runs the tools itself") {
    Rig r;
    r.script->agent = true;
    const TrackId a = r.addTrack("Lead");
    auto& answer = r.script->call("track_edit", renaming("Lead", "Melody"));
    answer.calls.push_back({"2", "track_edit", renaming("Melody", "Tune"), {}});
    answer.text = {"Renamed."};
    r.ask("Rename it");
    CHECK(r.song().findTrack(a)->name == "Tune");
    CHECK(r.ai.conversation().turns.back().edits == 2);
    CHECK(r.ai.conversation().session == "session-1");
    CHECK(r.ai.conversation().messages.size() == 2);
    REQUIRE(r.session->run("edit_undo"));
    CHECK(r.song().findTrack(a)->name == "Lead");
    // The next request knows the session and what it has heard.
    r.script->say("Hi");
    r.ask("Hello");
    CHECK(r.script->requests.back().session == "session-1");
    CHECK(r.script->requests.back().heard == 2);
}

TEST_CASE("conversations are kept for each song") {
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File folder = juce::File::createTempFile("bitlody-test");
    folder.createDirectory();
    const juce::File songs = folder.getChildFile("songs");
    songs.createDirectory();
    auto o = quiet();
    o.settingsDir = folder.getChildFile("settings");
    const auto script = std::make_shared<Script>();
    std::string id;
    {
        auto session = createSession(o);
        Assistant ai(*session, withScript(script));
        script->call("song_read", Json::object());
        script->say("A nice song.");
        ai.send("What do you think?");
        REQUIRE(waitUntil([&] { return !ai.isBusy(); }));
        ai.startNew();
        CHECK(ai.conversation().empty());
        script->say("Hi.");
        ai.send("Second one");
        REQUIRE(waitUntil([&] { return !ai.isBusy(); }));
        REQUIRE(ai.conversations().size() == 2);
        CHECK(ai.conversations().front().title == "Second one");
        id = ai.conversations().back().id;
        REQUIRE(session->saveSong(songs.getChildFile("a.bitlody")));
        session->newSong();
        CHECK(ai.conversation().empty());
        CHECK(ai.conversations().empty());
    }
    {
        auto session = createSession(o);
        Assistant ai(*session, withScript(script));
        CHECK(ai.conversation().empty());
        REQUIRE(session->openSong(songs.getChildFile("a.bitlody")));
        REQUIRE(ai.conversations().size() == 2);
        CHECK(ai.conversation().title == "Second one");         // goes on where it was
        ai.open(id);
        REQUIRE(ai.conversation().entries.size() == 3);
        CHECK(ai.conversation().entries[0].text == "What do you think?");
        CHECK(ai.conversation().entries[1].command == "song_read");
        script->say("Still nice.");
        ai.send("And now?");
        REQUIRE(waitUntil([&] { return !ai.isBusy(); }));
        const Json& messages = script->requests.back().messages;
        REQUIRE(messages.size() == 5);
        CHECK(messages[2].at("content")[0].at("type") == "tool_result");
        const Conversation gone = ai.conversation();
        ai.remove(id);
        CHECK(ai.conversation().empty());
        CHECK(ai.conversations().size() == 1);
        ai.restore(gone);                                       // the user has changed their mind
        CHECK(ai.conversations().size() == 2);
        CHECK(ai.conversation().id == id);
        CHECK(ai.conversation().entries.size() == gone.entries.size());
    }
    folder.deleteRecursively();
}

TEST_CASE("a song that is closed during an answer keeps its conversation") {
    Rig r;
    r.script->say("Thinking about it").hangs = true;
    r.ai.send("What about the old song?");
    REQUIRE(waitUntil([&] { return r.ai.phase() == Phase::writing; }));
    const Project old = r.song();
    r.session->newSong();
    CHECK_FALSE(r.ai.isBusy());
    CHECK(r.ai.conversation().empty());
    CHECK(r.ai.conversations().empty());
    r.script->say("Hello.");
    r.ask("What about the new song?");
    CHECK(r.ai.conversations().size() == 1);

    r.doc().load(old);
    REQUIRE(r.ai.conversations().size() == 1);
    REQUIRE(r.ai.conversation().entries.size() == 3);
    CHECK(r.ai.conversation().entries[0].text == "What about the old song?");
    CHECK(r.ai.conversation().entries[1].text == "Thinking about it");
    CHECK(r.last().code == "stopped");
}

TEST_CASE("another service or model answers from the next request on") {
    juce::ScopedJuceInitialiser_GUI init;
    auto session = createSession(quiet());
    const auto script = std::make_shared<Script>();
    int made = 0;
    auto o = withScript(script);
    o.makeProvider = [&made, make = withScript(script).makeProvider] {
        ++made;
        return make();
    };
    Assistant ai(*session, o);
    Setup setup;
    setup.service = Service::claudeKey;
    ai.configure(setup);
    script->call("song_read", Json::object());
    script->say("Done.");
    script->say("Hi.");
    ai.send("First");
    REQUIRE(script->requests.size() == 1);
    setup.claudeModel = "claude-haiku-5-5";
    ai.configure(setup);                    // in the middle of the turn
    REQUIRE(waitUntil([&] { return !ai.isBusy(); }));
    REQUIRE(script->requests.size() == 2);
    CHECK(script->requests[1].model == kDefaultClaude);
    CHECK(made == 1);
    ai.send("Second");
    REQUIRE(waitUntil([&] { return !ai.isBusy(); }));
    REQUIRE(script->requests.size() == 3);
    CHECK(script->requests[2].model == "claude-haiku-5-5");
    CHECK(made == 2);
}

TEST_CASE("looking for Claude Code in two places at once is one search") {
    juce::ScopedJuceInitialiser_GUI init;
    auto session = createSession(quiet());
    std::atomic<int> searches{0};
    std::atomic<bool> over{false};
    AssistantOptions o;
    o.secrets = memorySecrets();
    o.findProgram = [&](const std::function<bool()>& stopped) {
        ++searches;
        while (!over && !stopped()) juce::Thread::sleep(2);
        return ClaudeProgram();
    };
    Assistant ai(*session, o);
    Setup setup;
    setup.service = Service::claudeCode;
    ai.configure(setup);
    ai.send("Hello");                       // the first request looks for the program
    CHECK(ai.isLooking());
    ai.lookForClaude();                     // and then the user opens the setup page
    over = true;
    REQUIRE(waitUntil([&] { return !ai.isBusy(); }));
    CHECK(searches == 1);
    CHECK(ai.conversation().entries.back().code == "no_program");
    CHECK_FALSE(ai.isLooking());
}

namespace {

// The system asks for permission first, and the user takes their time.
class SlowSecrets final : public SecretStore {
public:
    bool set(const std::string&, const std::string&) override { return true; }
    std::optional<std::string> get(const std::string&) override {
        ++waiting;
        while (!allowed) juce::Thread::sleep(2);
        --waiting;
        return std::string("key");
    }
    bool has(const std::string&) override { return true; }
    void remove(const std::string&) override {}
    std::atomic<bool> allowed{false};
    std::atomic<int> waiting{0};
};

}  // namespace

TEST_CASE("nothing waits for the permission to read a key") {
    juce::ScopedJuceInitialiser_GUI init;
    auto session = createSession(quiet());
    const auto secrets = std::make_shared<SlowSecrets>();
    const auto begin = juce::Time::getMillisecondCounter();
    {
        AssistantOptions o;
        o.secrets = secrets;
        Assistant ai(*session, o);
        Setup setup;
        setup.service = Service::claudeKey;
        setup.claudeAddress = "http://127.0.0.1:9";         // nobody is there
        ai.configure(setup);
        REQUIRE(ai.isReady());
        for (const char* text : {"One", "Two"}) {
            ai.send(text);
            CHECK(ai.isBusy());
            ai.stop();
            CHECK_FALSE(ai.isBusy());
        }
        REQUIRE(waitUntil([&] { return secrets->waiting == 2; }));
        ai.send("Three");
    }
    CHECK(juce::Time::getMillisecondCounter() - begin < 3000);
    secrets->allowed = true;
    REQUIRE(waitUntil([&] { return secrets->waiting == 0; }));
    juce::MessageManager::getInstance()->runDispatchLoopUntil(30);     // what they report is not for anybody any more
}

TEST_CASE("what was said is kept when the panel goes away in the middle") {
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File folder = juce::File::createTempFile("bitlody-test");
    auto o = quiet();
    o.settingsDir = folder;
    auto session = createSession(o);
    const auto script = std::make_shared<Script>();
    {
        Assistant ai(*session, withScript(script));
        script->say("I would begin with").hangs = true;
        ai.send("What first?");
        REQUIRE(waitUntil([&] { return ai.phase() == Phase::writing; }));
    }
    Assistant ai(*session, withScript(script));
    REQUIRE(ai.conversation().entries.size() == 3);
    CHECK(ai.conversation().entries[1].text == "I would begin with");
    CHECK(ai.conversation().entries[2].code == "stopped");
    folder.deleteRecursively();
}

TEST_CASE("the assistant can go away at any time") {
    juce::ScopedJuceInitialiser_GUI init;
    auto session = createSession(quiet());
    const auto script = std::make_shared<Script>();
    {
        Assistant ai(*session, withScript(script));
        script->say("Hello").hangs = true;
        ai.send("Hi");
        waitUntil([&] { return ai.phase() == Phase::writing; });
    }
    juce::MessageManager::getInstance()->runDispatchLoopUntil(30);
    CHECK(script->requests.size() == 1);
}
