// What the mixer does as a whole: selection, keys, scrolling, order and groups, drops, changes made by others.
#include "Rig.h"

#include "api/Session.h"
#include "ui/SongWatch.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/DragItems.h"

#include <algorithm>
#include <string>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

using Names = std::vector<std::string>;

struct Band : Rig {
    explicit Band(int width = 1160, int height = 364) : Rig(width, height) {}
    TrackId kick = add("Kick"), snare = add("Snare"), bass = add("Bass"), lead = add("Lead"), hall = add("Hall", "return");
    std::string id(TrackId t, const char* part) const { return "mixer." + t.str() + "." + part; }
    TrackId selected() const { return session->editor().track; }
    // Where the strip of a track is drawn, from its left edge.
    float x(TrackId t) const { return strip(t).areaIn(root).x; }
    // Takes a strip by its name and brings the name to the middle of another one, shifted by `off`.
    void carry(TrackId what, TrackId to, float off = 0.0f) {
        const RectF from = where(id(what, "name")), there = where(id(to, "name"));
        drag(id(what, "name"), there.cx() - from.cx() + off, 0.0f);
    }
};

}  // namespace

// -------------------------------------------------------------------------------------- selection
TEST_CASE("a click on the name or the background selects, Ctrl adds, Shift takes everything between") {
    Band r;
    r.click(r.id(r.bass, "name"));
    CHECK(r.selected() == r.bass);
    CHECK(r.ui.editor().selectedTracks().size() == 1);
    r.click(r.id(r.kick, "name"), kCtrl);
    CHECK(r.ui.editor().selectedTracks().size() == 2);
    r.click(r.id(r.kick, "name"), kCtrl);
    CHECK(r.ui.editor().selectedTracks().size() == 1);
    CHECK(r.selected() == r.bass);
    r.click(r.id(r.kick, "name"));
    r.click(r.id(r.lead, "name"), kShift);
    CHECK(r.ui.editor().selectedTracks().size() == 4);
    // A plain click on one of them leaves only that one.
    r.click(r.id(r.snare, "name"));
    CHECK(r.ui.editor().selectedTracks() == std::vector<TrackId>{r.snare});
    // The background of a strip, too.
    const RectF strip = r.strip(r.lead).areaIn(r.root);
    r.input.click(strip.x + 2.0f, strip.bottom() - 4.0f);
    CHECK(r.selected() == r.lead);
    r.click("mixer.master.name");
    CHECK(r.selected() == r.song().master->id);
}

TEST_CASE("using a control selects its strip, but keeps a selection of several") {
    Band r;
    r.click(r.id(r.kick, "name"));
    r.drag(r.id(r.bass, "volume"), 0.0f, 20.0f);
    CHECK(r.selected() == r.bass);
    r.pick({r.kick, r.snare});
    r.drag(r.id(r.kick, "pan"), 10.0f, 0.0f);
    CHECK(r.ui.editor().selectedTracks().size() == 2);
    r.drag(r.id(r.lead, "pan"), 10.0f, 0.0f);
    CHECK(r.ui.editor().selectedTracks() == std::vector<TrackId>{r.lead});
}

TEST_CASE("the arrow keys go through the strips and change the level") {
    Band r;
    r.click(r.id(r.kick, "name"));
    CHECK(r.key("right"));
    CHECK(r.selected() == r.snare);
    r.key("left");
    r.key("left");
    CHECK(r.selected() == r.kick);                           // the end
    for (int i = 0; i < 9; ++i) r.key("right");
    CHECK(r.selected() == r.song().master->id);
    r.click(r.id(r.kick, "name"));
    r.key("shift+right");
    r.key("shift+right");
    CHECK(r.ui.editor().selectedTracks().size() == 3);
    r.key("shift+left");
    CHECK(r.ui.editor().selectedTracks().size() == 2);

    const auto steps = r.steps();
    r.key("up");
    r.key("up");
    r.key("shift+down");
    CHECK(r.track(r.kick).volumeDb == Approx(0.9));
    CHECK(r.track(r.snare).volumeDb == Approx(0.9));
    CHECK(r.track(r.bass).volumeDb == 0.0);
    CHECK(r.steps() == steps + 1);                           // quick strokes are one step of undo
    r.settle();
    r.key("up");
    CHECK(r.steps() == steps + 2);
    CHECK(r.bubbles() == 1);                                 // the new level, beside the handle
    r.input.move(-10.0f, -10.0f);
    r.run(2.0);
    CHECK(r.bubbles() == 0);
}

TEST_CASE("levels leave silence and reach it with the arrow keys") {
    Band r;
    r.command("track_set", {{"track", r.kick.str()}, {"volume", -59.8}});
    r.settle();
    r.click(r.id(r.kick, "name"));
    r.key("down");
    CHECK(r.track(r.kick).volumeDb == kSilenceDb);
    r.key("down");
    CHECK(r.track(r.kick).volumeDb == kSilenceDb);
    r.key("up");
    CHECK(r.track(r.kick).volumeDb == -60.0);
    r.command("track_set", {{"track", r.kick.str()}, {"volume", 11.8}});
    r.settle();
    r.key("up");
    r.key("up");
    CHECK(r.track(r.kick).volumeDb == 12.0);
}

TEST_CASE("M, S and the other keys of tracks act on the selection") {
    Band r;
    r.pick({r.kick, r.snare});
    r.panel->takeFocus();
    const auto press = [&](const char* action) {
        const auto* shortcut = shortcuts(r.ui).byId(action);
        INFO(action);
        REQUIRE(shortcut != nullptr);
        REQUIRE_FALSE(shortcut->keys.empty());
        REQUIRE(r.key(shortcut->keys.front().describe()));
        r.settle();
    };
    press("track.mute");
    CHECK(r.track(r.kick).mute);
    CHECK(r.track(r.snare).mute);
    press("track.mute");
    CHECK_FALSE(r.track(r.kick).mute);
    press("track.solo");
    CHECK(r.track(r.snare).solo);
    press("track.solo");
    press("track.group");
    const TrackId group = r.track(r.kick).parent;
    REQUIRE(group);
    CHECK(r.track(r.snare).parent == group);
    r.pick({group});
    press("track.ungroup");
    CHECK_FALSE(r.track(r.kick).parent);
    r.pick({r.kick});
    press("edit.duplicate");
    CHECK(r.song().tracks.size() == 6);
    press("edit.select_all");
    CHECK(r.ui.editor().selectedTracks().size() == 6);
    press("edit.select_none");
    CHECK(r.ui.editor().selectedTracks().size() == 1);
    r.pick({r.snare});
    press("edit.delete");
    CHECK(r.song().findTrack(r.snare) == nullptr);
    r.pick({r.bass});
    press("edit.rename");
    CHECK(r.find(r.id(r.bass, "name.entry")) != nullptr);
}

// -------------------------------------------------------------------------------------- scrolling
TEST_CASE("the wheel scrolls the strips, the master stays, and no value changes") {
    Band r(700, 364);
    for (int i = 0; i < 12; ++i) r.add("Track " + std::to_string(i));
    r.panel->scrollTo(0.0, false);
    r.settle();
    const float before = r.x(r.bass), master = r.view("mixer.master").areaIn(r.root).x;
    const auto steps = r.steps();
    r.wheel(r.id(r.bass, "volume"), -0.5f);
    CHECK(r.panel->scrollPosition() > 30.0);
    CHECK(r.x(r.bass) < before - 30.0f);
    CHECK(r.view("mixer.master").areaIn(r.root).x == master);
    CHECK(r.steps() == steps);
    r.wheel("mixer", -50.0f);
    const double end = r.panel->scrollPosition();
    r.wheel("mixer", -5.0f);
    CHECK(r.panel->scrollPosition() == end);
    CHECK(r.find("mixer.add_track") != nullptr);
    r.panel->takeFocus();
    r.key("pageup");
    r.settle();
    CHECK(r.panel->scrollPosition() < end);
    // Strips that are far away do not take part in frames.
    r.panel->scrollTo(0.0, false);
    r.settle();
    CHECK_FALSE(r.strip(r.hall).isVisible());
}

TEST_CASE("a track that is selected somewhere else comes into view, a click never scrolls") {
    Band r(700, 364);
    for (int i = 0; i < 12; ++i) r.add("Track " + std::to_string(i));
    r.panel->scrollTo(0.0, false);
    r.settle();
    r.ui.editor().track = r.hall;
    r.ui.editor().tracks.clear();
    r.ui.editor().notify();
    r.settle();
    CHECK(r.panel->scrollPosition() > 100.0);
    CHECK(r.strip(r.hall).isVisible());
    r.panel->scrollTo(20.0, false);
    r.settle();
    r.click(r.id(r.kick, "name"));
    CHECK(r.panel->scrollPosition() == 20.0);
}

TEST_CASE("Ctrl and the wheel change the width of the strips, and it is remembered") {
    Band r;
    REQUIRE(r.strip(r.kick).layout().size == StripWidth::wide);              // few strips, much room
    r.wheel(r.id(r.kick, "volume"), -0.5f, kCtrl);
    CHECK(r.strip(r.kick).layout().size == StripWidth::normal);
    r.wheel(r.id(r.kick, "volume"), -0.5f, kCtrl);
    CHECK(r.strip(r.kick).layout().size == StripWidth::narrow);
    CHECK(r.session->settings().get<std::string>("mixer.width", "") == "narrow");
    MixerPanel other(r.ui);
    CHECK(other.width() == MixerPanel::Width::narrow);
    auto parts = r.panel->parts();
    parts.sends = false;
    r.panel->setParts(parts);
    r.settle();
    CHECK(r.find(r.id(r.kick, "send.") + r.hall.str()) == nullptr);
    MixerPanel third(r.ui);
    CHECK_FALSE(third.parts().sends);
    CHECK(third.parts().devices);
}

// ------------------------------------------------------------------------------------------ order
TEST_CASE("strips are dragged to another place") {
    Band r;
    REQUIRE(r.order() == Names{"Kick", "Snare", "Bass", "Lead", "Hall"});
    const auto steps = r.steps();
    r.carry(r.kick, r.bass);
    CHECK(r.order() == Names{"Snare", "Bass", "Kick", "Lead", "Hall"});
    CHECK(r.steps() == steps + 1);
    r.carry(r.lead, r.snare, -10.0f);
    CHECK(r.order() == Names{"Lead", "Snare", "Bass", "Kick", "Hall"});
    // Strips stand where their tracks are.
    CHECK(r.x(r.lead) < r.x(r.snare));
    CHECK(r.x(r.snare) < r.x(r.bass));
    // Returns stay behind all others.
    r.carry(r.lead, r.hall, 200.0f);
    CHECK(r.order() == Names{"Snare", "Bass", "Kick", "Lead", "Hall"});
    r.carry(r.hall, r.snare, -50.0f);
    CHECK(r.order() == Names{"Snare", "Bass", "Kick", "Lead", "Hall"});
}

TEST_CASE("a strip that is put back changes nothing, and Esc puts it back") {
    Band r;
    const auto steps = r.steps();
    const float home = r.x(r.kick);
    r.press(r.id(r.kick, "name"));
    r.move(150.0f, 0.0f);
    CHECK(r.x(r.kick) == Approx(home + 150.0f).margin(1.1));
    r.move(2.0f, 0.0f);
    r.release();
    CHECK(r.steps() == steps);
    r.press(r.id(r.kick, "name"));
    r.move(260.0f, 0.0f);
    r.key("esc");
    r.settle();
    r.move(280.0f, 0.0f);
    r.release();
    CHECK(r.order() == Names{"Kick", "Snare", "Bass", "Lead", "Hall"});
    CHECK(r.steps() == steps);
    CHECK(r.x(r.kick) == Approx(home).margin(1.1));
}

TEST_CASE("selected strips are dragged together") {
    Band r;
    r.pick({r.kick, r.bass});
    r.carry(r.kick, r.lead);
    CHECK(r.order() == Names{"Snare", "Lead", "Kick", "Bass", "Hall"});
    CHECK(r.ui.editor().selectedTracks().size() == 2);
}

TEST_CASE("strips go into groups and out of them, groups take their members along") {
    Band r;
    const TrackId drums = r.group({r.kick, r.snare}, "Drums");
    REQUIRE(r.order() == Names{"Drums", "Drums/Kick", "Drums/Snare", "Bass", "Lead", "Hall"});
    r.carry(r.bass, r.snare, -20.0f);
    CHECK(r.order() == Names{"Drums", "Drums/Kick", "Drums/Bass", "Drums/Snare", "Lead", "Hall"});
    r.carry(r.kick, r.lead);
    CHECK_FALSE(r.track(r.kick).parent);
    CHECK(r.order() == Names{"Drums", "Drums/Bass", "Drums/Snare", "Lead", "Kick", "Hall"});
    r.carry(drums, r.kick, 30.0f);
    CHECK(r.order() == Names{"Lead", "Kick", "Drums", "Drums/Bass", "Drums/Snare", "Hall"});
    CHECK(r.x(r.bass) > r.x(drums));
}

TEST_CASE("a folded group hides its members, which go on sounding") {
    Band r;
    const TrackId drums = r.group({r.kick, r.snare}, "Drums");
    const float bass = r.x(r.bass);
    const RectF name = r.where(r.id(drums, "name"));
    r.input.click(name.right() - 6.0f, name.cy());
    r.settle();
    CHECK(r.track(drums).folded);
    CHECK_FALSE(r.strip(r.kick).isVisible());
    CHECK(r.x(r.bass) < bass - 100.0f);
    // Peaks of hidden strips are not lost.
    r.levels[r.kick] = levelOf(3.0);
    r.run(0.1);
    r.levels.clear();
    r.settle();
    r.command("track_view", {{"track", drums.str()}, {"folded", false}});
    r.settle();
    CHECK(r.strip(r.kick).isVisible());
    CHECK(r.strip(r.kick).meter().hintText().find("+3.0") != std::string::npos);
    CHECK(r.x(r.bass) == Approx(bass).margin(0.6));
    // "Show me" opens it.
    r.command("track_view", {{"track", drums.str()}, {"folded", true}});
    r.settle();
    CHECK_FALSE(r.panel->locate(r.kick, {}, {}, false).has_value());
    const auto there = r.panel->locate(r.kick, {}, {}, true);
    r.settle();
    REQUIRE(there.has_value());
    CHECK(there->x == Approx(r.x(r.kick)).margin(1.1));
}

// ------------------------------------------------------------------------------------------ drops
TEST_CASE("a sound dropped on a strip belongs to it, on an empty place it makes a track") {
    Band r;
    const DragItem chorus = deviceDrag(r.ui, *findDeviceSpec("chorus")), synth = deviceDrag(r.ui, *findDeviceSpec("chip"));
    const auto drop = [&](const DragItem& item, float x, float y) {
        r.ui.overlay->startDrag(item, *r.panel);
        r.ui.overlay->dragMoved(x, y);
        r.run(0.1);
        r.ui.overlay->dragEnded(true);
        r.settle();
    };
    const RectF strip = r.strip(r.bass).areaIn(r.root);
    drop(chorus, strip.cx(), strip.cy());
    CHECK(r.track(r.bass).devices.back()->type == "chorus");
    const auto count = r.song().tracks.size();
    const RectF plus = r.where("mixer.add_track");
    drop(synth, plus.cx(), plus.cy());
    CHECK(r.song().tracks.size() == count + 1);
    // An instrument has no place on a return: it gets a track of its own, and the "+" says so.
    const RectF hall = r.strip(r.hall).areaIn(r.root);
    drop(synth, hall.cx(), hall.cy());
    CHECK(r.song().tracks.size() == count + 2);
    CHECK(r.track(r.hall).devices.size() <= 1);
}

// ------------------------------------------------------------------------- changes made by others
TEST_CASE("strips follow the song: new ones, deleted ones, another song") {
    Band r;
    r.ai("track_add", {{"name", "Choir"}});
    r.run(0.05);
    const auto it = std::find_if(r.song().tracks.begin(), r.song().tracks.end(), [](const auto& t) { return t->name == "Choir"; });
    REQUIRE(it != r.song().tracks.end());
    const TrackId choir = (*it)->id;
    CHECK(r.strip(choir).isVisible());
    CHECK(r.ui.watch->aiGlow(choir) > 0.0f);
    r.settle();
    r.ai("track_remove", {{"track", choir.str()}});
    r.settle();
    CHECK(r.panel->strip(choir) == nullptr);
    // A change of a value arrives at the control.
    r.ai("track_set", {{"track", r.bass.str()}, {"volume", -8}});
    r.settle();
    CHECK(r.strip(r.bass).fader().value() == -8.0);
    REQUIRE(r.doc().undo());
    r.settle();
    CHECK(r.strip(r.bass).fader().value() == 0.0);
    r.session->newSong();
    r.settle();
    CHECK(r.panel->strip(r.bass) == nullptr);
    CHECK(r.find("mixer.master.volume") != nullptr);
}

TEST_CASE("an empty song says what to do, and the button works") {
    Rig r;
    CHECK(r.song().tracks.empty());
    CHECK(r.find("mixer.add_track") == nullptr);
    r.panel->takeFocus();
    CHECK(r.key("right"));
    CHECK(r.key("up"));                                      // the master is all there is
    r.key("del");
    CHECK(r.toasts.empty());
    r.add("First");
    CHECK(r.find("mixer.add_track") != nullptr);
}

TEST_CASE("a proposal of an AI is shown as ghosts and changes nothing") {
    Band r;
    r.addDevice(r.bass, "eq");
    auto& proposal = r.session->proposals().begin("More room", Actor::ai("Claude"));
    const auto propose = [&](const std::string& name, Json params) {
        bool done = false;
        r.session->runAs(Actor::ai("Claude"), proposal.id, name, std::move(params), [&](CommandResult result) {
            INFO(name);
            CHECK(result.ok());
            done = true;
        });
        REQUIRE(r.waitUntil([&] { return done; }));
    };
    const auto revision = r.doc().revision();
    propose("track_set", {{"track", r.bass.str()}, {"volume", -6}, {"pan", 0.5}});
    propose("track_add", {{"name", "Choir"}});
    propose("track_remove", {{"track", r.lead.str()}});
    propose("device_add", {{"track", r.bass.str()}, {"device", "chorus"}});
    r.settle();
    CHECK(r.doc().revision() == revision);
    CHECK(r.track(r.bass).volumeDb == 0.0);
    CHECK(r.strip(r.bass).fader().value() == 0.0);
    const Project* then = r.ui.watch->proposed();
    REQUIRE(then != nullptr);
    const auto choir = std::find_if(then->tracks.begin(), then->tracks.end(), [](const auto& t) { return t->name == "Choir"; });
    REQUIRE(choir != then->tracks.end());
    const std::string ghost = "mixer." + (*choir)->id.str() + ".ghost";      // `then` is gone when the proposal is
    CHECK(r.find(ghost) != nullptr);
    // The strips work on.
    r.drag(r.id(r.kick, "volume"), 0.0f, 10.0f);
    CHECK(r.track(r.kick).volumeDb < 0.0);
    const std::string accepted = proposal.id;                // the proposal itself may go away
    REQUIRE(r.session->proposals().accept(accepted));
    r.settle();
    CHECK(r.track(r.bass).volumeDb == -6.0);
    CHECK(r.song().findTrack(r.lead) == nullptr);
    CHECK(r.find(ghost) == nullptr);
}

TEST_CASE("a strip whose track is deleted while it is dragged is let go") {
    Band r;
    r.press(r.id(r.kick, "name"));
    r.move(120.0f, 0.0f);
    r.ai("track_remove", {{"track", r.kick.str()}});
    r.run(0.1);
    r.move(200.0f, 0.0f);
    r.release();
    CHECK(r.order() == Names{"Snare", "Bass", "Lead", "Hall"});
    r.drag(r.id(r.snare, "volume"), 0.0f, 10.0f);
    CHECK(r.track(r.snare).volumeDb < 0.0);
}

// --------------------------------------------------------------------------------- whole settings
TEST_CASE("the settings of a channel are copied as a whole") {
    Band r;
    r.command("track_set", {{"track", r.bass.str()}, {"volume", -4}, {"pan", -0.3}});
    r.command("send_set", {{"track", r.bass.str()}, {"to", r.hall.str()}, {"level", -9}});
    r.addDevice(r.bass, "compressor");
    const auto instrument = [&](TrackId t) { return r.track(t).devices.front()->type; };
    const std::string own = instrument(r.lead);
    r.addDevice(r.lead, "chorus");
    r.pick({r.bass});
    r.panel->takeFocus();
    REQUIRE(r.key("ctrl+c"));
    r.pick({r.lead, r.kick});
    r.panel->takeFocus();
    const auto steps = r.steps();
    REQUIRE(r.key("ctrl+v"));
    r.settle();
    CHECK(r.steps() == steps + 1);
    for (const TrackId t : {r.lead, r.kick}) {
        CHECK(r.track(t).volumeDb == -4.0);
        CHECK(r.track(t).pan == Approx(-0.3));
        REQUIRE(r.track(t).sends.size() == 1);
        CHECK(r.track(t).sends.front().levelDb == -9.0);
        CHECK(r.track(t).devices.back()->type == "compressor");
        CHECK(instrument(t) == own);                         // the sound stays
    }
    CHECK(r.track(r.lead).devices.back()->id != r.track(r.bass).devices.back()->id);
    CHECK(std::none_of(r.track(r.lead).devices.begin(), r.track(r.lead).devices.end(), [](const auto& d) { return d->type == "chorus"; }));
    r.panel->resetMix({r.lead, r.kick});
    r.settle();
    CHECK(r.track(r.lead).volumeDb == 0.0);
    CHECK(r.track(r.kick).sends.empty());
}

// ------------------------------------------------------------------------------------------ menus
TEST_CASE("the menu of a strip has everything one can do with it") {
    Band r;
    const TrackId drums = r.group({r.kick, r.snare}, "Drums");
    r.click(r.id(r.bass, "name"), kRight);
    const auto items = r.menu();
    CHECK(r.selected() == r.bass);
    for (const char* text : {"Rename", "Colour", "Output", "Drums", "Add return", "Copy channel settings", "Paste channel settings", "Reset volume", "Mute", "Solo", "Duplicate", "Delete"}) {
        INFO(text);
        CHECK(Rig::item(items, text) != nullptr);
    }
    CHECK_FALSE(Rig::item(items, "Paste channel settings")->enabled);
    r.choose("Drums");
    CHECK(r.track(r.bass).parent == drums);
    r.click(r.id(r.lead, "name"), kRight);
    r.choose("Rename");
    CHECK(r.find(r.id(r.lead, "name.entry")) != nullptr);
    r.key("esc");
    r.click(r.id(r.hall, "name"), kRight);
    CHECK(Rig::item(r.menu(), "Output") == nullptr);
    r.ui.overlay->close();
    r.settle();
    r.click("mixer.master.name", kRight);
    CHECK_FALSE(r.menu().empty());
    r.ui.overlay->close();
}

TEST_CASE("the view menu says what is shown") {
    Band r;
    r.click("mixer.options");
    r.choose("Sends");
    CHECK_FALSE(r.panel->parts().sends);
    r.click("mixer.options");
    CHECK_FALSE(Rig::item(r.menu(), "Sends")->checked);
    r.choose("Spectrum and loudness");
    CHECK_FALSE(r.panel->showsAnalysis());
    CHECK(r.find("mixer.loudness") == nullptr);
}

TEST_CASE("the tools in the tab bar do the same") {
    Band r;
    View* const tools = r.panel->dockTools();
    REQUIRE(tools != nullptr);
    r.root.addAndMakeVisible(*tools);
    tools->setBounds(0, 0, 500, 36);
    r.settle();
    r.click("mixer.tools.devices");
    CHECK_FALSE(r.panel->parts().devices);
    r.click("mixer.tools.devices");
    CHECK(r.panel->parts().devices);
    r.click(r.id(r.kick, "mute"));
    CHECK(r.view<TogglePill>("mixer.tools.unmute").isOn());
    r.click("mixer.tools.unmute");
    CHECK_FALSE(r.track(r.kick).mute);
    CHECK_FALSE(r.view<TogglePill>("mixer.tools.unmute").isOn());
    r.levels[r.kick] = levelOf(3.0);
    r.run(0.05);
    r.levels.clear();
    r.click("mixer.tools.peaks");
    CHECK(r.strip(r.kick).meter().hintText().find("-inf") != std::string::npos);
    // In a narrow bar the least important ones give way.
    tools->setBounds(0, 0, 120, 36);
    r.settle();
    CHECK(r.find("mixer.tools.width") == nullptr);
    CHECK(r.find("mixer.tools.unmute") != nullptr);
    r.root.removeChildComponent(tools);
}

TEST_CASE("another song starts afresh, also when its tracks have the same ids") {
    Band r;
    r.levels[r.kick] = levelOf(3.0);
    r.run(0.05);
    r.levels.clear();
    CHECK(r.strip(r.kick).meter().hintText().find("+3.0") != std::string::npos);
    r.press(r.id(r.kick, "name"));
    r.move(150.0f, 0.0f);                                    // and right during a drag
    const float home = r.x(r.snare);
    r.doc().load(Project(r.song()));
    r.settle();
    r.move(170.0f, 0.0f);
    r.release();
    CHECK(r.order() == Names{"Kick", "Snare", "Bass", "Lead", "Hall"});
    CHECK(r.x(r.kick) < r.x(r.snare));
    CHECK(r.x(r.snare) >= home);
    CHECK(r.strip(r.kick).meter().hintText().find("-inf") != std::string::npos);
}
