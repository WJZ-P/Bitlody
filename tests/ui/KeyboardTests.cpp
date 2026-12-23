// Keys: who gets them, the computer keyboard as an instrument, proposals, and that every shortcut does something.
#include "Rig.h"

#include "core/Edit.h"
#include "ui/SongWatch.h"

using namespace bitlody;
using namespace bitlody::ui;
using namespace bitlody::ui::test;
using Catch::Approx;

TEST_CASE("the computer keyboard plays notes") {
    Rig rig;
    rig.addTrack();
    REQUIRE(rig.key("ctrl+t"));
    REQUIRE(rig.editor().typingKeyboard);

    rig.hold('Z');
    CHECK(rig.sounds(48));                          // C3
    rig.hold('Q');
    CHECK(rig.sounds(60));
    rig.hold('Q');                                  // the system repeats keys that are held
    rig.letGo('Z');
    CHECK_FALSE(rig.sounds(48));
    CHECK(rig.sounds(60));

    // The octave changes while a key is held: its note still ends.
    rig.key("=");
    CHECK(rig.editor().typingOctave == 5);
    rig.letGo('Q');
    CHECK_FALSE(rig.sounds(60));
    rig.hold('Z');
    CHECK(rig.sounds(60));
    rig.letGo('Z');
    rig.key("-");
    rig.key("]");
    CHECK(rig.window->typing().velocity() == 110);

    SECTION("letters belong to it, Shift reaches their shortcuts") {
        const bool muted = rig.song().findTrack(rig.editor().track)->mute;
        CHECK(rig.key("m"));
        CHECK(rig.song().findTrack(rig.editor().track)->mute == muted);
        CHECK(rig.key("shift+m"));
        CHECK(rig.song().findTrack(rig.editor().track)->mute != muted);
        rig.mods = juce::ModifierKeys(juce::ModifierKeys::shiftModifier);
        rig.hold('S');
        CHECK_FALSE(rig.sounds(49));
        rig.letGo('S');
        rig.mods = {};
    }
    SECTION("nothing goes on sounding when it is switched off") {
        rig.hold('Z');
        rig.key("ctrl+t");
        CHECK_FALSE(rig.sounds(48));
        rig.hold('X');
        CHECK_FALSE(rig.sounds(50));
    }
    SECTION("a dialog ends all notes and gets the keys") {
        rig.hold('Z');
        rig.ui().overlay->showDialog("Title", "Message", {});
        rig.window->typing().keysMoved();           // what its timer does
        CHECK_FALSE(rig.sounds(48));
        rig.hold('X');
        CHECK_FALSE(rig.sounds(50));
    }
    SECTION("so does another program") {
        rig.hold('Z');
        rig.window->typing().isInFront = [] { return false; };
        rig.window->typing().keysMoved();
        CHECK_FALSE(rig.sounds(48));
    }
    SECTION("and a text field") {
        rig.hold('Z');
        rig.ui().overlay->askText("Name", "", [](std::string) {});
        rig.hold('X');
        CHECK_FALSE(rig.sounds(48));
        CHECK_FALSE(rig.sounds(50));
    }
    CHECK(rig.window->hintText().empty() == !rig.editor().typingKeyboard);
}

TEST_CASE("Tab and Esc decide about a proposal, wherever the keyboard is") {
    Rig rig;
    rig.addTrack("Mine");
    const auto propose = [&] {
        auto& store = rig.session->proposals();
        Proposal& p = store.begin("A second track", Actor::ai("Claude Code"));
        const std::string id = p.id;
        rig.session->runAs(Actor::ai("Claude Code"), id, "track_add", {{"name", "Theirs"}}, [](CommandResult r) { REQUIRE(r); });
        store.find(id)->state = Proposal::State::ready;
        store.touched(*store.find(id));
        rig.frames(2);
    };
    const auto tracks = [&] { return rig.song().tracks.size(); };

    propose();
    CHECK(rig.find("proposal.accept") != nullptr);
    CHECK(rig.key("tab"));
    CHECK(tracks() == 2);
    rig.frames();
    CHECK(rig.find("proposal.accept") == nullptr);

    propose();
    CHECK(rig.key("esc"));
    CHECK(tracks() == 2);
    CHECK(rig.session->proposals().pending() == nullptr);
    // The message has a way back.
    rig.clickToast();
    CHECK(rig.session->proposals().pending() != nullptr);
    rig.frames();
    rig.click("proposal.accept");
    CHECK(tracks() == 3);

    // While something is dragged Esc belongs to the drag.
    propose();
    rig.input->press(700, 300);
    rig.key("esc");
    CHECK(rig.session->proposals().pending() != nullptr);
    rig.input->release(700, 300);
    rig.key("esc");
    CHECK(rig.session->proposals().pending() == nullptr);
}

TEST_CASE("the space bar plays from everywhere, but not while typing") {
    Rig rig;
    rig.addTrack();
    CHECK(rig.key("space"));
    CHECK(rig.session->engine().transport().playing);
    CHECK(rig.key("space"));
    CHECK_FALSE(rig.session->engine().transport().playing);
    rig.ui().overlay->askText("Name", "", [](std::string) {});
    rig.key("space");
    CHECK_FALSE(rig.session->engine().transport().playing);
}

TEST_CASE("window actions do what they say") {
    Rig rig;
    auto& s = rig.session->settings();
    rig.key("ctrl+=");
    CHECK(s.get("ui.zoom", 0.0f) == Approx(1.1f));
    rig.key("ctrl+-");
    rig.key("ctrl+-");
    CHECK(s.get("ui.zoom", 0.0f) == Approx(0.9f));
    for (int i = 0; i < 12; ++i) rig.key("ctrl+-");
    CHECK(s.get("ui.zoom", 0.0f) == Approx(0.75f));
    rig.key("ctrl+0");
    CHECK(s.get("ui.zoom", 1.0f) == 1.0f);

    auto& e = rig.editor();
    rig.key("j");
    CHECK_FALSE(e.snap);
    rig.key("alt+4");
    CHECK(e.grid == kTicksPerBeat / 2);
    rig.key("alt+0");
    CHECK(e.grid == 0);
    rig.key("alt+,");
    CHECK(e.triplets);
    rig.key("f");
    CHECK_FALSE(e.followPlayhead);
    runShortcut(rig.ui(), "view.fullscreen");
    CHECK(rig.fullScreens == 1);
    rig.key("f1");
    rig.frames(2);
    CHECK(rig.find("settings.shortcuts") != nullptr);
    rig.key("esc");
    rig.frames();
    CHECK_FALSE(rig.dialogIsOpen());
    rig.key("ctrl+f");
    CHECK(rig.window->activePanel() != nullptr);
    rig.key("esc");
    rig.key("ctrl+k");
    CHECK(rig.top() != nullptr);
}

TEST_CASE("no shortcut is without effect") {
    Rig rig;
    REQUIRE(rig.session->run("track_add", {{"name", "Lead"}}));
    REQUIRE(rig.session->run("clip_add", {{"track", rig.editor().track.str()}, {"at", "1"}, {"length", "4 bars"}}));
    auto& e = rig.editor();
    const ClipId clip = rig.song().findTrack(e.track)->clips.front()->id;
    e.clip = clip;
    e.clips = {clip};
    e.notify();
    Proposal& proposal = rig.session->proposals().begin("Something", Actor::ai("Claude Code"));
    std::set<std::string> alive;
    const std::pair<unsigned, const char*> panels[] = {{scope::arrangement, "view.arrangement"}, {scope::roll, "view.piano_roll"}, {scope::steps, "view.step_grid"}, {scope::audio, "view.audio_clip"}, {scope::mixer, "view.mixer"}};
    const auto tryAll = [&] {
        for (const auto& s : shortcuts(rig.ui()).all()) {
            for (const auto& [scopes, show] : panels) {
                if ((s.scopes & scopes) == 0 && s.scopes != scope::everywhere && s.scopes != scope::proposal) continue;
                const View* before = rig.window->activePanel();
                runShortcut(rig.ui(), show);
                if (rig.editor().dock == DockTab::none && rig.window->activePanel() == before) runShortcut(rig.ui(), show);
                rig.frames(1);
                if (canRunShortcut(rig.ui(), s.id)) alive.insert(s.id);
            }
        }
    };
    tryAll();                                       // a clip is selected
    REQUIRE(rig.session->run("notes_write", {{"clip", clip.str()}, {"notes", Json::array({Json({{"p", "C3"}, {"at", "1:1"}, {"len", 1}}), Json({{"p", "C3"}, {"at", "1:2"}, {"len", 1}})})}}));
    e.notes.clear();
    for (const auto& n : rig.song().findClip(clip)->midi->notes) e.notes.push_back(n.id);
    e.notify();
    tryAll();                                       // and now some notes
    REQUIRE(proposal.doc->edit(EditInfo("A note", proposal.author), [&](Project& p) { return edit::editNotes(p, clip, [&](MidiContent& m) -> Result<void> {
        Note n;
        n.id = p.makeId<NoteId>();
        n.start = kTicksPerBeat;
        n.pitch = 64;
        m.notes.push_back(n);
        return {};
    }); }).ok());
    proposal.state = Proposal::State::ready;
    rig.session->proposals().touched(proposal);
    rig.frames();
    tryAll();                                       // and a proposal for them
    const TrackId group = rig.addTrack("Group", "group");
    e.track = group;
    e.notify();
    tryAll();                                       // and a group

    std::string dead;
    for (const auto& s : shortcuts(rig.ui()).all())
        if (alive.count(s.id) == 0) dead += s.id + std::string(" ");
    INFO("without effect: " << dead);
    CHECK(dead.empty());
}
