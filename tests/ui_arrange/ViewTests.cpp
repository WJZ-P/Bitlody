// Scrolling, zooming, following, keys, menus, and what happens around the song itself.
#include "Rig.h"
#include "ui/SongWatch.h"
#include "ui/song/DragItems.h"

using namespace arrange_test;

TEST_CASE("the wheel scrolls, with Ctrl it zooms around the pointer") {
    Rig r;
    (void) r.notes(r.lead, 0, 64 * kBar);
    const float x = r.x(4 * kBar), y = r.y(r.bass);
    const double before = r.editor().arrangeEndBeat - r.editor().arrangeStartBeat;
    r.input.wheel(x, y, 0.0f, 1.0f, kMod);
    r.frames(60);
    CHECK(r.editor().arrangeEndBeat - r.editor().arrangeStartBeat < before);
    CHECK(r.x(4 * kBar) == Approx(x).margin(1.5));
    const double start = r.editor().arrangeStartBeat;
    r.input.wheel(x, y, 0.0f, -1.0f, kShift);
    r.frames(60);
    CHECK(r.editor().arrangeStartBeat > start);
    const double span = r.editor().arrangeEndBeat - r.editor().arrangeStartBeat;
    r.input.wheel(x, y, 0.0f, -1.0f);                   // up and down: everything fits, so nothing happens
    r.frames(60);
    CHECK(r.editor().arrangeEndBeat - r.editor().arrangeStartBeat == Approx(span));
}

TEST_CASE("Z shows the selection and goes back") {
    Rig r;
    (void) r.notes(r.lead, 0, 40 * kBar);
    const ClipId a = r.notes(r.bass, 8 * kBar, 2 * kBar);
    r.editor().clips = {a};
    r.editor().notify();
    const double start = r.editor().arrangeStartBeat, end = r.editor().arrangeEndBeat;
    REQUIRE(r.shortcut("view.zoom_selection"));
    r.frames(60);
    CHECK(r.editor().arrangeStartBeat == Approx(32.0).margin(1.0));
    CHECK(r.editor().arrangeEndBeat == Approx(40.0).margin(1.0));
    REQUIRE(r.shortcut("view.zoom_selection"));
    r.frames(60);
    CHECK(r.editor().arrangeStartBeat == Approx(start).margin(0.1));
    CHECK(r.editor().arrangeEndBeat == Approx(end).margin(0.1));
    REQUIRE(r.shortcut("view.zoom_all"));
    r.frames(60);
    CHECK(r.editor().arrangeEndBeat >= 160.0);
}

TEST_CASE("arrow keys go through tracks and clips, Enter opens and closes the editor") {
    Rig r;
    const ClipId a = r.notes(r.bass, 0, kBar), b = r.notes(r.bass, 2 * kBar, kBar);
    r.click(70, r.name(r.lead));
    REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::downKey)));
    CHECK(r.editor().track == r.bass);
    REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::rightKey)));
    CHECK(r.editor().clips == std::vector<ClipId>{a});
    REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::rightKey)));
    CHECK(r.editor().clips == std::vector<ClipId>{b});
    REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::leftKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK(r.editor().clips.size() == 2);
    r.editor().dock = DockTab::none;
    REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::rightKey)) == true);
    r.editor().clips = {b};
    r.editor().clip = b;
    REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::returnKey)));
    r.frames(2);
    CHECK(r.editor().dock == DockTab::pianoRoll);
    REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK(r.editor().dock == DockTab::none);
}

TEST_CASE("nudging moves selected clips by a grid step; several presses are one step for undo") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, kBar);
    r.click(r.x(kBar + kBar / 2), r.y(r.lead, 0.7f));
    const auto steps = r.steps();
    REQUIRE(r.shortcut("edit.nudge_right"));
    REQUIRE(r.shortcut("edit.nudge_right"));
    CHECK(r.clip(a).start == kBar + 2 * kTicksPerBeat);
    REQUIRE(r.shortcut("edit.nudge_left_fine"));
    CHECK(r.clip(a).start == kBar + 2 * kTicksPerBeat - kTicksPerBeat / 10);
    CHECK(r.steps() == steps + 1);
}

TEST_CASE("clipboard keys act on clips") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, kBar);
    CHECK_FALSE(canRunShortcut(r.ui, "edit.delete"));   // nothing is selected
    r.click(r.x(kBar / 2), r.y(r.lead, 0.7f));
    REQUIRE(r.shortcut("edit.duplicate"));
    REQUIRE(r.track(r.lead).clips.size() == 2);
    CHECK(r.track(r.lead).clips[1]->start == kBar);
    REQUIRE(r.shortcut("edit.duplicate_linked"));
    REQUIRE(r.track(r.lead).clips.size() == 3);
    CHECK(r.track(r.lead).clips[2]->linkGroup != 0);
    REQUIRE(r.shortcut("edit.select_all"));
    CHECK(r.editor().clips.size() == 3);
    REQUIRE(r.shortcut("edit.mute"));
    CHECK(r.clip(a).muted);
    REQUIRE(r.shortcut("edit.cut"));
    CHECK(r.track(r.lead).clips.empty());
    r.ui.engine().setPosition(4 * kBar);
    r.frames(2);
    REQUIRE(r.shortcut("edit.paste"));
    REQUIRE(r.track(r.lead).clips.size() == 3);
    CHECK(r.track(r.lead).clips[0]->start == 4 * kBar);
    REQUIRE(r.shortcut("edit.join"));
    CHECK(r.track(r.lead).clips.size() == 1);
    REQUIRE(r.shortcut("edit.select_none"));
    CHECK(r.editor().clips.empty());
}

TEST_CASE("every key of this panel does something") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, 4 * kBar);
    REQUIRE(r.session->run("track_group", {{"track", Json::array({r.lead.str()})}}));
    r.frames(10);
    r.ui.engine().setPosition(kBar);
    r.click(r.x(2 * kBar), r.y(r.lead, 0.7f));
    CHECK(r.editor().isSelected(a));
    for (const Shortcut& s : shortcuts(r.ui).all()) {
        const bool elsewhere = !s.command.empty() || (s.scopes & (scope::everywhere | scope::arrangement)) == 0;
        if (elsewhere) continue;
        // These belong to the window or to other panels.
        static const std::vector<std::string> window = {"transport.edit_tempo", "transport.edit_position", "view.dock", "view.browser", "view.ai_panel", "view.search_browser", "ai.ask", "ui.zoom_in", "ui.zoom_out", "ui.zoom_auto",
                                                        "palette.open", "typing_keyboard", "settings.open", "shortcuts.open", "view.fullscreen", "song.new", "song.open", "song.save", "song.save_as", "song.export", "edit.quantize_options", "edit.join"};
        if (std::find(window.begin(), window.end(), s.id) != window.end()) continue;
        INFO(s.id);
        CHECK(canRunShortcut(r.ui, s.id));
    }
}

TEST_CASE("the view follows the playhead until the user looks elsewhere") {
    Rig r;
    (void) r.notes(r.lead, 0, 64 * kBar);
    r.ui.engine().playFrom(0);
    r.frames(3);
    REQUIRE(r.ui.engine().transport().playing);
    const double end = r.editor().arrangeEndBeat;
    r.ui.engine().setPosition(static_cast<Tick>(end * static_cast<double>(kTicksPerBeat) * 0.98));
    for (int i = 0; i < 40; ++i) {
        r.ui.engine().pump(800);
        r.frames();
    }
    CHECK(r.editor().arrangeStartBeat > end * 0.5);
    const double now = r.editor().arrangeStartBeat;
    r.input.wheel(600, 200, 0.0f, 1.0f, kShift);        // back to the left
    r.frames(60);
    const double looked = r.editor().arrangeStartBeat;
    CHECK(looked < now);
    r.frames(60);
    CHECK(r.editor().arrangeStartBeat == Approx(looked));
    r.ui.engine().stop();
}

TEST_CASE("an empty song invites, and is ready for the first track") {
    Rig r;
    r.doc().load(Project());
    r.frames(5);
    View* empty = r.input.findById("arrange.empty");
    REQUIRE(empty != nullptr);
    CHECK(empty->isVisible());
    CHECK(r.input.key(juce::KeyPress(juce::KeyPress::downKey)) == r.input.key(juce::KeyPress(juce::KeyPress::downKey)));       // no crash
    for (const char* id : {"edit.delete", "track.automation", "track.fold", "view.zoom_all", "clip.next", "track.next", "menu.context", "view.zoom_in_vertical"}) (void) r.shortcut(id);
    REQUIRE(r.session->run("track_add", {{"name", "First"}}));
    r.frames(5);
    CHECK_FALSE(empty->isVisible());
    CHECK(r.input.findById("arrange.timeline")->isVisible());
}

TEST_CASE("the panel says where things are, and brings them into view") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, kBar), distant = r.notes(r.bass, 200 * kBar, kBar);
    auto* locator = dynamic_cast<Locator*>(r.panel.get());
    REQUIRE(locator != nullptr);
    const auto here = locator->locate({}, a, {}, false);
    REQUIRE(here.has_value());
    CHECK(here->x == Approx(r.x(kBar)).margin(1.5));
    CHECK(here->right() == Approx(r.x(2 * kBar)).margin(1.5));
    CHECK_FALSE(locator->locate({}, distant, {}, false).has_value());
    const auto there = locator->locate({}, distant, {}, true);
    REQUIRE(there.has_value());
    r.frames(90);
    CHECK(there->x == Approx(r.x(200 * kBar)).margin(2.0));
    const auto header = locator->locate(r.voice, {}, {}, false);
    REQUIRE(header.has_value());
    CHECK(header->cy() == Approx(r.y(r.voice)).margin(1.0));
}

TEST_CASE("a proposal shows its clips and tracks as ghosts, and goes without a trace") {
    Rig r;
    (void) r.notes(r.lead, 0, kBar);
    Proposal& idea = r.session->proposals().begin("Strings", Actor::ai("Helper"));
    REQUIRE(idea.doc->edit(EditInfo("Strings", Actor::ai("Helper")), [](Project& p) -> Result<void> {
        edit::NewTrack t;
        t.name = "Strings";
        const auto id = edit::addTrack(p, t);
        if (!id) return id.error();
        const auto clip = edit::addMidiClip(p, *id, 2 * kBar, 4 * kBar, "Strings");
        if (!clip) return clip.error();
        return {};
    }));
    r.session->proposals().touched(idea);
    r.frames(60);
    CHECK(r.song().tracks.size() == 3);                 // the song itself has not changed
    REQUIRE(r.ui.watch->proposed() != nullptr);
    CHECK(r.ui.watch->proposed()->tracks.size() == 4);
    TrackId strings;
    for (const auto& t : r.ui.watch->proposed()->tracks)
        if (t->name == "Strings") strings = t->id;
    CHECK(r.input.findById("arrange." + strings.str()) == nullptr);     // a ghost, not a header with controls
    // Esc means "no thanks" while it is on show.
    r.panel->takeFocus();
    REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::escapeKey)));
    r.frames(60);
    CHECK(r.ui.watch->proposed() == nullptr);
    CHECK(r.song().tracks.size() == 3);
}

TEST_CASE("nothing is drawn again while nothing moves") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, 2 * kBar);
    r.sound(0, 4 * kBar);
    r.volumeLane(r.lead, {{0, -6.0, 0.0, false}, {kBar, 0.0, 0.0, false}});
    const auto isStill = [&] {
        r.frames(240);
        r.ui.frameRequested = false;
        r.frames(3);
        return !r.ui.frameRequested;
    };
    CHECK(isStill());
    r.input.move(r.x(kBar), r.y(r.lead));               // over a clip
    CHECK(isStill());
    r.click(r.x(kBar), r.y(r.lead));
    CHECK(r.editor().isSelected(a));
    CHECK(isStill());
    r.input.move(60, r.name(r.bass));                   // over a header
    CHECK(isStill());
    r.ui.engine().playFrom(0);
    r.frames(3);
    CHECK(r.ui.frameRequested);
    r.ui.engine().stop();
    CHECK(isStill());
}

TEST_CASE("right clicks open menus and leave the song alone") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, kBar);
    const auto steps = r.steps();
    const juce::ModifierKeys right(juce::ModifierKeys::rightButtonModifier);
    r.input.click(r.x(kBar / 2), r.y(r.lead, 0.7f), right);
    r.frames(10);
    CHECK(r.ui.overlay->isOpenFor(r.view("arrange.timeline")));
    CHECK(r.editor().isSelected(a));
    r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
    r.frames(10);
    CHECK_FALSE(r.ui.overlay->isOpenFor(r.view("arrange.timeline")));
    CHECK(r.editor().isSelected(a));                    // Esc has closed the menu, nothing more
    r.input.click(60, r.name(r.bass), right);
    r.frames(10);
    CHECK(r.ui.overlay->isOpenFor(r.view("arrange.headers")));
    CHECK(r.editor().track == r.bass);
    r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
    r.input.click(r.x(kBar * 5), r.placeOf("arrange.ruler").y + 28.0f, right);
    r.frames(10);
    CHECK(r.ui.overlay->isOpenFor(r.view("arrange.ruler")));
    r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
    CHECK(r.steps() == steps);
}
