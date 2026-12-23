// Asking, watching what the AI does, and deciding about it: the whole panel, used like a person does.
#include "Rig.h"

#include "core/Edit.h"
#include "ui/ai/Steps.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using assistant::Entry;
using assistant::Mode;

namespace {

bool contains(const std::vector<std::string>& list, const std::string& part) {
    return std::any_of(list.begin(), list.end(), [&](const std::string& s) { return s.find(part) != std::string::npos; });
}

// What a model calls to give a track another volume or name.
Json volumeOf(const char* track, const char* volume) { return {{"ops", Json::array({Json({{"op", "set"}, {"track", track}, {"volume", volume}})})}}; }
Json removing(const char* track) { return {{"ops", Json::array({Json({{"op", "remove"}, {"track", track}})})}}; }

void select(Rig& r, ClipId clip, const char* track) {
    auto& e = r.ui.editor();
    e.track = r.track(track);
    e.clip = clip;
    e.clips = {clip};
    e.notes.clear();
    e.notify();
    r.run(0.1);
}

double volume(const Rig& r, const char* track) { return r.song().findTrack(r.track(track))->volumeDb; }

// What JUCE calls for an input method, reduced to what matters here.
void compose(TextBox& b, const std::string& text) {
    const int from = b.getHighlightedRegion().getStart();
    b.insertTextAtCaret(toJuce(text));
    b.setTemporaryUnderlining({juce::Range<int>(from, from + toJuce(text).length())});
}

}  // namespace

// ------------------------------------------------------------------------------------------- asking
TEST_CASE("without anybody to talk to the panel shows how to set somebody up") {
    Rig r(nullptr);
    CHECK(r.sees("ai.setup"));
    CHECK_FALSE(r.sees("ai.composer"));
    CHECK_FALSE(r.sees("ai.setup.back"));
}

TEST_CASE("a question is sent with Enter and answered") {
    const auto script = std::make_shared<Script>();
    script->say("The bass is **too loud**. Shall I turn it down?");
    Rig r(script);
    REQUIRE(r.sees("ai.composer"));
    CHECK_FALSE(r.sees("ai.setup"));
    CHECK(r.suggestions().size() == 4);
    r.click("ai.input");
    CHECK_FALSE(r.get<Button>("ai.send").isEnabled());
    r.type("How is the mix?");
    CHECK(r.text() == "How is the mix?");
    CHECK(r.get<Button>("ai.send").isEnabled());
    CHECK(r.key("enter"));
    CHECK(r.text().empty());
    r.settle();
    REQUIRE(script->requests.size() == 1);
    const auto& entries = r.assistant().conversation().entries;
    REQUIRE(entries.size() == 2);
    CHECK(entries[1].text == "The bass is **too loud**. Shall I turn it down?");
    CHECK(contains(r.suggestions(), "Go ahead"));
}

TEST_CASE("Shift+Enter starts a line, spaces alone are not sent") {
    const auto script = std::make_shared<Script>();
    Rig r(script);
    r.click("ai.input");
    r.type("one");
    r.key("shift+enter");
    r.type("two");
    CHECK(r.text() == "one\ntwo");
    r.get<TextArea>("ai.input").clear();
    r.type("   ");
    r.key("enter");
    CHECK(script->requests.empty());
}

TEST_CASE("Enter during the composition of a word belongs to the input method") {
    const auto script = std::make_shared<Script>();
    Rig r(script);
    r.click("ai.input");
    auto& field = r.get<TextArea>("ai.input");
    compose(field, "ni hao");
    REQUIRE(field.isComposing());
    r.key("enter");
    CHECK(script->requests.empty());
}

TEST_CASE("a suggestion is asked with one click") {
    const auto script = std::make_shared<Script>();
    script->say("Fine.");
    Rig r(script);
    r.click("ai.suggestion.1");
    r.settle();
    REQUIRE(script->requests.size() == 1);
    CHECK(r.assistant().conversation().entries[0].text.find("drum") != std::string::npos);
}

TEST_CASE("text that is written while the AI works is handed over later") {
    const auto script = std::make_shared<Script>();
    script->say("Thinking about it").hangs = true;
    Rig r(script);
    r.click("ai.input");
    r.send("First");
    r.until([&] { return r.assistant().phase() == assistant::Phase::writing; });
    CHECK(r.sees("ai.stop"));
    r.send("Second");
    const auto& entries = r.assistant().conversation().entries;
    CHECK(entries.back().text == "Second");
    CHECK(entries.back().waiting);
    // The round button stops as long as the field is empty.
    r.click("ai.send");
    CHECK_FALSE(r.assistant().isBusy());
    CHECK_FALSE(r.sees("ai.stop"));
}

// --------------------------------------------------------------------------------------------- tags
TEST_CASE("tags follow the selection until the user changes them") {
    const auto script = std::make_shared<Script>();
    script->say("ok");
    script->say("ok");
    Rig r(script);
    makeSong(r);
    select(r, r.clip("Bass line"), "Bass");
    const std::string bass = "ai.tag." + r.clip("Bass line").str(), chords = "ai.tag." + r.clip("Chords").str();
    CHECK(r.sees(bass));
    select(r, r.clip("Chords"), "Keys");
    CHECK_FALSE(r.sees(bass));
    CHECK(r.sees(chords));

    // The x removes it for this question.
    const RectF tag = r.where(chords);
    r.input->click(tag.right() - 8.0f, tag.cy());
    r.run(0.2);
    CHECK_FALSE(r.sees(chords));
    select(r, r.clip("Bass line"), "Bass");
    CHECK_FALSE(r.sees(bass));
    r.click("ai.input");
    r.send("Something else");
    r.settle();
    CHECK(r.assistant().conversation().entries[0].subjects.empty());
    CHECK(r.sees(bass));                                    // the next one begins with the selection again

    // A clip that disappears takes its tag along.
    r.command("clip_remove", {{"clip", r.clip("Bass line").str()}});
    r.run(0.2);
    CHECK_FALSE(r.sees(bass));
}

TEST_CASE("@ finds things in the song by their names") {
    const auto script = std::make_shared<Script>();
    script->say("ok");
    Rig r(script);
    makeSong(r);
    r.click("ai.input");
    r.type("Make @ba");
    REQUIRE(r.sees("ai.mentions"));
    r.key("down");
    r.key("up");
    r.key("enter");
    CHECK_FALSE(r.sees("ai.mentions"));
    CHECK(script->requests.empty());                        // that Enter was for the list
    CHECK(r.text() == "Make @Bass ");
    CHECK(r.sees("ai.tag." + r.track("Bass").str()));
    r.type("louder");
    r.key("enter");
    r.settle();
    REQUIRE(r.assistant().conversation().entries[0].subjects.size() == 1);
    CHECK(r.assistant().conversation().entries[0].subjects[0].id == r.track("Bass").str());

    r.type("mail me@ba");                                   // not meant
    CHECK_FALSE(r.sees("ai.mentions"));
    r.get<TextArea>("ai.input").clear();
    r.type("@");
    CHECK(r.sees("ai.mentions"));
    r.key("esc");
    CHECK_FALSE(r.sees("ai.mentions"));
    CHECK(r.text() == "@");
    r.get<TextArea>("ai.input").clear();
    r.click("ai.mention");                                  // the button does the same
    CHECK(r.text() == "@");
    REQUIRE(r.sees("ai.mentions"));
    const RectF list = r.where("ai.mentions");
    r.input->click(list.cx(), list.y + 5.0f + 25.0f * 1.5f);
    r.run(0.1);
    CHECK_FALSE(r.sees("ai.mentions"));
    CHECK(r.text().size() > 2);
}

TEST_CASE("other panels can start a question") {
    const auto script = std::make_shared<Script>();
    Rig r(script);
    makeSong(r);
    REQUIRE(r.ui.askAi);
    r.ui.askAi({r.clip("Chords").str()}, "Make this warmer");
    r.run(0.2);
    CHECK(r.text() == "Make this warmer");
    CHECK(r.sees("ai.tag." + r.clip("Chords").str()));
    CHECK(r.get<TextArea>("ai.input").hasFocus());
    CHECK(script->requests.empty());                        // the user sends it
}

TEST_CASE("things that are dragged into the field are mentioned") {
    const auto script = std::make_shared<Script>();
    Rig r(script);
    makeSong(r);
    auto& composer = r.get<Composer>("ai.composer");
    DragItem item;
    item.kind = "preset";
    item.label = "Warm Bass";
    REQUIRE(composer.canDrop(item, 20.0f, 20.0f));
    composer.drop(item, 20.0f, 20.0f);
    CHECK(r.text() == "\"Warm Bass\" ");
    DragItem file;
    file.kind = "file";
    file.data = {{"path", "/samples/kick.wav"}};
    composer.drop(file, 20.0f, 20.0f);
    CHECK(r.text() == "\"Warm Bass\" \"/samples/kick.wav\" ");
}

// ------------------------------------------------------------------------------------ what it does
TEST_CASE("work shows up as steps, and the turn can be taken back") {
    const auto script = std::make_shared<Script>();
    script->call("track_edit", volumeOf("Bass", "-9dB"));
    script->call("track_edit", volumeOf("Keys", "-7dB"));
    script->say("Softer now.");
    Rig r(script);
    makeSong(r);
    r.click("ai.input");
    r.send("Softer please");
    r.settle();
    CHECK(volume(r, "Bass") == Catch::Approx(-9.0));
    REQUIRE(r.sees("ai.steps"));
    CHECK(r.get<StepsBlock>("ai.steps").getHeight() < 30);
    r.click("ai.steps");
    r.run(0.5);
    CHECK(r.get<StepsBlock>("ai.steps").getHeight() > 50);
    CHECK(contains(r.suggestions(), "Another version"));

    REQUIRE(r.sees("ai.turn.revert"));
    r.click("ai.turn.revert");
    r.run(0.3);
    CHECK(volume(r, "Bass") == Catch::Approx(0.0));
    CHECK(volume(r, "Keys") == Catch::Approx(0.0));
    CHECK_FALSE(r.sees("ai.turn.revert"));
    CHECK(contains(r.suggestions(), "Another idea"));
}

TEST_CASE("undo in the main menu is noticed by the turn") {
    const auto script = std::make_shared<Script>();
    script->call("track_edit", volumeOf("Bass", "-9dB"));
    script->say("Softer now.");
    Rig r(script);
    makeSong(r);
    r.click("ai.input");
    r.send("Softer please");
    r.settle();
    REQUIRE(r.sees("ai.turn.revert"));
    REQUIRE(r.session->run("edit_undo"));
    r.rest();
    CHECK_FALSE(r.sees("ai.turn.revert"));
    REQUIRE(r.session->run("edit_redo"));
    r.rest();
    CHECK(r.sees("ai.turn.revert"));
}

TEST_CASE("the activity list shows all AIs, leads to the place and takes single steps back") {
    const auto script = std::make_shared<Script>();
    Rig r(script);
    makeSong(r);
    CHECK_FALSE(r.sees("ai.activity"));
    r.command("track_edit", volumeOf("Bass", "-9dB"), "Claude Code");
    r.command("track_edit", volumeOf("Keys", "-7dB"), "Codex");
    r.rest();
    REQUIRE(r.sees("ai.activity"));
    const RectF list = r.where("ai.activity");
    r.input->click(list.x + 80.0f, list.y + 30.0f + 18.0f);
    r.run(0.1);
    REQUIRE(r.revealed.size() == 1);
    CHECK(std::get<0>(r.revealed.back()) == r.track("Bass"));

    r.input->click(list.right() - 26.0f, list.y + 30.0f + 18.0f);
    r.run(0.4);
    CHECK(volume(r, "Bass") == Catch::Approx(0.0));
    CHECK(volume(r, "Keys") == Catch::Approx(-7.0));
    REQUIRE(r.sees("ai.activity.undo_turn"));
    r.click("ai.activity.undo_turn");
    r.run(0.4);
    CHECK(volume(r, "Keys") == Catch::Approx(0.0));
    CHECK_FALSE(r.sees("ai.activity.undo_turn"));

    // Folded away, only its title stays.
    r.click("ai.activity.fold");
    r.run(0.4);
    CHECK(r.where("ai.activity").h == Catch::Approx(30.0f));
}

TEST_CASE("following the AI is calm") {
    const auto script = std::make_shared<Script>();
    Rig r(script);
    makeSong(r);
    r.command("track_edit", volumeOf("Bass", "-9dB"), "Claude Code");
    r.run(1.0);
    CHECK(r.revealed.empty());                              // only when it is switched on
    r.click("ai.activity.follow");
    for (int i = 0; i < 10; ++i) r.command("track_edit", volumeOf(i % 2 == 0 ? "Keys" : "Bass", ("-" + std::to_string(i + 2) + "dB").c_str()), "Claude Code");
    r.run(0.3);
    CHECK(r.revealed.size() <= 2);
    r.run(1.5);
    REQUIRE(!r.revealed.empty());
    CHECK(r.revealed.size() <= 3);
    CHECK(std::get<0>(r.revealed.back()) == r.track("Bass"));   // where it was last
}

TEST_CASE("a problem can be tried again") {
    const auto script = std::make_shared<Script>();
    script->fail("offline");
    script->say("Here I am.");
    Rig r(script);
    r.click("ai.input");
    r.send("Hello");
    r.settle();
    REQUIRE(r.assistant().conversation().entries.back().kind == Entry::Kind::notice);
    CHECK(r.suggestions().empty());
    REQUIRE(r.sees("ai.retry"));
    r.click("ai.retry");
    r.settle();
    CHECK(r.assistant().conversation().entries.back().text == "Here I am.");
    CHECK_FALSE(r.sees("ai.retry"));
}

// ---------------------------------------------------------------------------------------- questions
TEST_CASE("before something is lost the user is asked in the panel") {
    const auto script = std::make_shared<Script>();
    script->call("track_edit", removing("Bass"));
    script->say("Gone.");
    script->call("track_edit", removing("Keys"));
    script->say("As you like.");
    Rig r(script);
    makeSong(r);
    r.click("ai.input");
    r.send("Remove the bass");
    REQUIRE(r.until([&] { return r.assistant().question() != nullptr; }));
    r.run(0.5);
    REQUIRE(r.sees("ai.question"));
    CHECK(r.song().tracks.size() == 3);
    r.click("ai.question.yes");
    r.settle();
    CHECK(r.song().tracks.size() == 2);
    CHECK_FALSE(r.sees("ai.question"));
    CHECK(r.get<ActivityPanel>("ai.activity").count() == 1);        // the refusal on the way there is nobody's business

    r.click("ai.input");
    r.send("And the keys");
    REQUIRE(r.until([&] { return r.assistant().question() != nullptr; }));
    r.run(0.5);
    r.click("ai.question.no");
    r.settle();
    CHECK(r.song().tracks.size() == 2);
}

TEST_CASE("in the third mode every edit is asked about") {
    const auto script = std::make_shared<Script>();
    script->call("track_edit", volumeOf("Bass", "-9dB"));
    script->call("track_edit", volumeOf("Keys", "-9dB"));
    script->say("Done.");
    Rig r(script);
    makeSong(r);
    r.click("ai.mode");
    CHECK(r.menu().size() == 3);
    r.choose("Ask me");
    CHECK(r.assistant().mode() == Mode::ask);
    r.click("ai.input");
    r.send("Softer please");
    REQUIRE(r.until([&] { return r.assistant().question() != nullptr; }));
    r.run(0.5);
    CHECK(volume(r, "Bass") == 0.0);
    REQUIRE(r.sees("ai.question.always"));
    r.click("ai.question.always");                          // the second edit goes through without another question
    r.settle();
    CHECK(volume(r, "Bass") == Catch::Approx(-9.0));
    CHECK(volume(r, "Keys") == Catch::Approx(-9.0));
}

// ---------------------------------------------------------------------------------------- proposals
namespace {

// A conversation that has led to a proposal about two tracks and the tempo.
struct Proposed {
    std::shared_ptr<Script> script = std::make_shared<Script>();
    std::optional<Rig> rig;
    Proposed() {
        script->call("track_edit", volumeOf("Bass", "-9dB"));
        script->call("track_edit", volumeOf("Keys", "-7dB"));
        script->say("What do you think?");
        rig.emplace(script);
        Rig& r = *rig;
        makeSong(r);
        r.click("ai.mode");
        r.choose("Suggest");
        REQUIRE(r.assistant().mode() == Mode::propose);
        r.click("ai.input");
        r.send("Softer please");
        r.settle();
        r.run(0.5);
        REQUIRE(r.session->proposals().pending() != nullptr);
        REQUIRE(r.session->proposals().pending()->state == Proposal::State::ready);
        CHECK(volume(r, "Bass") == 0.0);
        REQUIRE(r.sees("ai.proposal"));
    }
};

}  // namespace

TEST_CASE("a proposal waits above the field and is accepted with Tab") {
    Proposed p;
    Rig& r = *p.rig;
    CHECK(r.where("ai.proposal").bottom() <= r.where("ai.composer").y + 0.5f);
    r.click("ai.input");
    CHECK(r.key("tab"));
    r.run(0.6);
    CHECK(volume(r, "Bass") == Catch::Approx(-9.0));
    CHECK(volume(r, "Keys") == Catch::Approx(-7.0));
    CHECK_FALSE(r.sees("ai.proposal"));
    REQUIRE(r.session->run("edit_undo"));                   // one step
    CHECK(volume(r, "Bass") == 0.0);
    CHECK(volume(r, "Keys") == 0.0);
}

TEST_CASE("Esc in the field rejects a proposal, and keeps the text") {
    Proposed p;
    Rig& r = *p.rig;
    r.click("ai.input");
    r.type("but");
    CHECK(r.key("esc"));
    r.run(0.6);
    CHECK(r.session->proposals().pending() == nullptr);
    CHECK_FALSE(r.sees("ai.proposal"));
    CHECK(volume(r, "Bass") == 0.0);
    CHECK(r.text() == "but");
    CHECK(r.get<TextArea>("ai.input").hasFocus());
    r.key("esc");                                           // now there is nothing else to leave
    CHECK_FALSE(r.get<TextArea>("ai.input").hasFocus());
}

TEST_CASE("a part of a proposal can be left out") {
    Proposed p;
    Rig& r = *p.rig;
    auto& card = r.get<ProposalCard>("ai.proposal");
    REQUIRE(card.parts().size() == 2);
    CHECK(card.parts()[0].name == "Bass");
    card.setPart(0, false);
    r.run(0.1);
    CHECK(card.parts().size() == 2);                        // it can be taken in again
    card.setPart(1, false);
    card.setPart(1, true);
    r.run(0.1);
    r.click("ai.proposal.accept");
    r.run(0.6);
    CHECK(volume(r, "Bass") == 0.0);
    CHECK(volume(r, "Keys") == Catch::Approx(-7.0));
}

TEST_CASE("both versions of a proposal can be heard") {
    Proposed p;
    Rig& r = *p.rig;
    auto& card = r.get<ProposalCard>("ai.proposal");
    CHECK_FALSE(card.compare().isOn());
    r.click("ai.proposal.play");
    CHECK(card.compare().isOn());
    CHECK(card.compare().version() == Compare::Version::after);
    r.panel->keyPressed(juce::KeyPress('v'));
    CHECK(card.compare().version() == Compare::Version::before);
    r.until([&] { return !card.compare().isRendering(); });
    CHECK_FALSE(card.compare().isRendering());
    CHECK(card.compare().problem().empty());
    r.run(0.2);
    r.click("ai.proposal.play");
    CHECK_FALSE(card.compare().isOn());
    // Deciding ends it.
    r.click("ai.proposal.play");
    r.click("ai.proposal.reject");
    r.run(0.5);
    CHECK_FALSE(card.compare().isOn());
}

// ------------------------------------------------------------------------------------ conversations
TEST_CASE("conversations are kept per song, can be opened again, deleted and brought back") {
    const auto script = std::make_shared<Script>();
    script->say("One.");
    script->say("Two.");
    Rig r(script);
    CHECK_FALSE(r.get<Button>("ai.new").isEnabled());
    r.click("ai.input");
    r.send("First question");
    r.settle();
    r.click("ai.new");
    r.run(0.3);
    CHECK(r.assistant().conversation().empty());
    CHECK(r.suggestions().size() == 4);
    r.click("ai.input");
    r.send("Second question");
    r.settle();
    r.click("ai.history");
    CHECK(contains(r.menu(), "First question"));
    r.choose("First question");
    REQUIRE(r.assistant().conversation().entries.size() == 2);
    CHECK(r.assistant().conversation().entries[1].text == "One.");

    r.click("ai.history");
    r.choose("Delete");
    CHECK(r.assistant().conversation().empty());
    REQUIRE(r.assistant().conversations().size() == 1);
    r.clickToast();
    CHECK(r.assistant().conversations().size() == 2);
    CHECK(r.assistant().conversation().entries[1].text == "One.");
}

// ----------------------------------------------------------------------------------- the panel itself
TEST_CASE("the panel works in both languages, all themes and any size") {
    Proposed p;
    Rig& r = *p.rig;
    r.command("track_edit", volumeOf("Drums", "-9dB"), "Codex");
    for (const auto& theme : allThemes()) {
        r.ui.theme = &theme;
        for (const bool chinese : {true, false}) {
            r.ui.chinese = chinese;
            r.run(0.05);
        }
    }
    const std::pair<int, int> sizes[] = {{1, 1}, {40, 40}, {120, 80}, {200, 200}, {316, 120}, {316, 300}, {600, 400}, {1200, 1600}, {316, 900}};
    for (const auto& [w, h] : sizes) {
        INFO(w << "x" << h);
        r.root.setBounds(0, 0, w, h);
        r.panel->setBounds(0, 0, w, h);
        r.run(0.1);
        CHECK(r.where("ai.composer").bottom() <= static_cast<float>(h) + 0.5f);
    }
    CHECK(r.sees("ai.proposal"));
    CHECK(r.sees("ai.composer"));
}

TEST_CASE("it may be closed at any moment") {
    const auto script = std::make_shared<Script>();
    script->say("Thinking").hangs = true;
    script->call("track_edit", removing("Bass"));
    {
        Rig r(script);
        r.click("ai.input");
        r.send("Hello");
        r.until([&] { return r.assistant().phase() == assistant::Phase::writing; });
        r.panel.reset();                                    // in the middle of an answer
        CHECK_FALSE(r.ui.askAi);
        r.run(0.1);
    }
    {
        Rig r(script);
        makeSong(r);
        r.click("ai.input");
        r.send("Remove the bass");
        REQUIRE(r.until([&] { return r.assistant().question() != nullptr; }));
        r.click("ai.mode");                                 // with a menu open
        r.panel.reset();
        r.run(0.1);
        CHECK(r.song().tracks.size() == 3);
    }
    {
        Proposed p;
        p.rig->click("ai.proposal.play");                   // and while something is being rendered
        p.rig->panel.reset();
        p.rig->run(0.3);
    }
}
