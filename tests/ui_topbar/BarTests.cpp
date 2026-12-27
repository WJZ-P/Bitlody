// Buttons, switches, lamps, the hint line and the logo.
#include "Rig.h"

#include "ui/topbar/History.h"
#include "ui/topbar/Pickers.h"

#include <cmath>
#include <utility>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

template <class T>
T& the(Rig& r, const std::string& id) {
    auto* view = dynamic_cast<T*>(r.find(id));
    INFO("view " << id);
    REQUIRE(view != nullptr);
    return *view;
}

}  // namespace

TEST_CASE("play and stop") {
    Rig r;
    r.addTrack("Lead");
    r.click("transport.play");
    r.play(0.6);
    CHECK(r.engine().transport().playing);
    const double at = r.engine().transport().tick;
    CHECK(at > 0.8 * kTicksPerBeat);

    r.click("transport.play");                              // stops where it is
    r.play(0.1);
    CHECK_FALSE(r.engine().transport().playing);
    CHECK(r.engine().transport().tick >= at);

    r.click("transport.stop");                              // back to where playback began
    r.play(0.05);
    CHECK(r.engine().transport().tick == Approx(0.0).margin(1.0));
    CHECK(r.steps() == r.doc().history().size());           // none of this can be undone
}

TEST_CASE("with the setting Space and the play button return to where playback began") {
    Rig r;
    r.addTrack("Lead");
    r.session->settings().set(TopBar::kReturnOnStop, true);
    r.engine().setPosition(kTicksPerBeat * 2);
    r.click("transport.play");
    r.play(0.4);
    REQUIRE(r.engine().transport().playing);
    r.click("transport.play");
    r.play(0.1);
    CHECK_FALSE(r.engine().transport().playing);
    CHECK(r.engine().transport().tick == Approx(kTicksPerBeat * 2.0).margin(1.0));
}

TEST_CASE("the loop, the metronome and what a right click offers") {
    Rig r;
    r.addTrack("Lead");
    r.click("transport.loop");
    r.frames(2);
    CHECK(r.song().loop.enabled);
    CHECK(r.song().loop.end == 4 * 4 * kTicksPerBeat);      // four bars, because nothing is selected
    CHECK(the<Button>(r, "transport.loop").isOn());
    r.click("transport.loop");
    r.frames(1);
    CHECK_FALSE(r.song().loop.enabled);
    CHECK_FALSE(the<Button>(r, "transport.loop").isOn());

    r.click("transport.metronome");
    r.frames(1);
    CHECK(r.engine().settings().metronome);
    CHECK(the<Button>(r, "transport.metronome").isOn());

    r.rightClick("transport.metronome");
    r.frames(20);
    REQUIRE(r.shows("metronome_options"));
    CHECK(r.ui.overlay->isOpenFor(*r.find("transport.metronome")));
    r.key("esc");
    r.settle();
    CHECK_FALSE(r.shows("metronome_options"));
}

TEST_CASE("the metronome can click only while something is recorded") {
    Rig r;
    r.addTrack("Lead");
    r.session->settings().set(kClickWhileRecording, true);
    CHECK_FALSE(r.engine().settings().metronome);
    r.click("transport.record");
    r.play(0.1);
    REQUIRE((r.engine().transport().recording || r.engine().transport().countIn > 0));
    CHECK(r.engine().settings().metronome);
    r.click("transport.stop");
    r.play(0.1);
    r.bar->poll();
    CHECK_FALSE(r.engine().settings().metronome);
}

TEST_CASE("solo and mute lamps show what is on and clear all of it in one step") {
    Rig r;
    const TrackId a = r.addTrack("A"), b = r.addTrack("B");
    r.addTrack("C");
    r.frames(2);
    CHECK_FALSE(r.find("topbar.clear_solo")->isEnabled());

    REQUIRE(r.session->run("track_solo", {{"track", Json::array({a.str(), b.str()})}, {"on", true}}));
    REQUIRE(r.session->run("track_mute", {{"track", b.str()}, {"on", true}}));
    r.frames(2);
    CHECK(the<TogglePill>(r, "topbar.clear_solo").isOn());
    CHECK(the<TogglePill>(r, "topbar.clear_mute").isOn());
    CHECK(contains(r.find("topbar.clear_solo")->hint, "2"));

    const auto steps = r.steps();
    r.click("topbar.clear_solo");
    r.frames(2);
    CHECK_FALSE(r.song().anySolo());
    CHECK(r.song().findTrack(b)->mute);                     // the other lamp has a click of its own
    CHECK(r.steps() == steps + 1);
    r.click("topbar.clear_mute");
    CHECK_FALSE(r.song().findTrack(b)->mute);
    REQUIRE(r.doc().undo());
    REQUIRE(r.doc().undo());
    CHECK((r.song().findTrack(a)->solo && r.song().findTrack(b)->solo));
}

TEST_CASE("the switches for the panels follow the editor and change it") {
    Rig r;
    EditorState& e = r.session->editor();
    e.dock = DockTab::stepGrid;
    e.notify();
    r.frames(2);
    CHECK(the<Button>(r, "topbar.dock").isOn());
    r.click("topbar.dock");
    CHECK(e.dock == DockTab::none);
    r.click("topbar.dock");
    CHECK(e.dock == DockTab::stepGrid);                     // the editor that was open before
    r.frames(1);
    r.click("topbar.mixer");
    CHECK(e.dock == DockTab::mixer);
    r.frames(1);
    CHECK_FALSE(the<Button>(r, "topbar.dock").isOn());
    r.click("topbar.dock");
    CHECK(e.dock == DockTab::stepGrid);
    for (const auto& [id, flag] : {std::pair<const char*, bool EditorState::*>{"topbar.browser", &EditorState::browserOpen}, std::pair<const char*, bool EditorState::*>{"topbar.ai", &EditorState::aiPanelOpen},
                                   std::pair<const char*, bool EditorState::*>{"transport.follow", &EditorState::followPlayhead}, std::pair<const char*, bool EditorState::*>{"transport.typing", &EditorState::typingKeyboard}}) {
        INFO(id);
        const bool before = e.*flag;
        r.click(id);
        r.frames(1);
        CHECK(e.*flag == !before);
        CHECK(the<Button>(r, id).isOn() == !before);
        r.click(id);
        CHECK(e.*flag == before);
    }
}

TEST_CASE("undo and redo say what they would do") {
    Rig r;
    r.frames(1);
    CHECK_FALSE(r.find("topbar.undo")->isEnabled());
    const TrackId t = r.addTrack("Lead", false);
    r.frames(2);
    CHECK(r.find("topbar.undo")->isEnabled());
    CHECK(contains(r.find("topbar.undo")->tooltip, undoLabel(r.ui)));
    CHECK_FALSE(undoLabel(r.ui).empty());
    r.click("topbar.undo");
    CHECK(r.song().findTrack(t) == nullptr);
    r.frames(2);
    CHECK(r.find("topbar.redo")->isEnabled());
    r.click("topbar.redo");
    CHECK(r.song().findTrack(t) != nullptr);
}

TEST_CASE("the history shows who did what and jumps to any step") {
    Rig r;
    r.addTrack("One", false);
    REQUIRE(r.doc().edit(EditInfo("Write a bass line", Actor::ai("Claude")), [](Project& p) -> Result<void> { p.name = "By the AI"; return {}; }));
    r.addTrack("Two", false);
    const auto steps = r.steps();
    r.click("topbar.history");
    r.frames(20);
    REQUIRE(r.shows("history.steps"));

    // From the keyboard: one step back is the state after what the AI did.
    r.key("down");
    r.frames(2);
    CHECK(r.steps() == steps - 1);
    CHECK(r.song().name == "By the AI");
    r.key("down");
    CHECK(r.song().name != "By the AI");
    r.key("up");
    r.key("up");
    CHECK(r.steps() == steps);
    r.key("esc");
    r.settle();
    CHECK_FALSE(r.shows("history"));

    r.ui.chinese = false;
    CHECK(whenText(r.ui, 1000.0, 1010.0) == "just now");
    CHECK(whenText(r.ui, 1000.0, 1000.0 + 60.0 * 5) == "5 min ago");
}

TEST_CASE("the history opens in a window of any width") {
    for (const int width : {1720, 1300, 1100, 960, 700}) {
        INFO(width);
        Rig r(width);
        r.addTrack("Lead");
        r.bar->menus().onHistory();
        r.frames(20);
        CHECK(r.shows("history"));
        r.key("esc");
        r.settle();
        CHECK_FALSE(r.shows("history"));
        if (!r.shows("topbar.undo")) continue;
        r.rightClick("topbar.undo");
        r.frames(20);
        CHECK(r.shows("history"));
    }
}

TEST_CASE("the hint line explains what the pointer is over") {
    Rig r;
    r.addTrack("Lead");
    r.frames(2);
    r.hover("display.tempo");
    CHECK(contains(r.hint(), "Tempo 120.00"));
    CHECK(contains(r.hint(), " · "));
    for (const char* id : {"topbar.cat", "topbar.undo", "topbar.redo", "topbar.history", "transport.stop", "transport.play", "transport.record", "transport.loop", "transport.metronome", "transport.follow", "transport.typing", "display.position", "display.time",
                           "display.tempo", "display.meter", "display.key", "topbar.clear_solo", "topbar.clear_mute", "topbar.scope", "master.meter", "master.peak", "engine.cpu", "topbar.export", "topbar.browser", "topbar.dock", "topbar.mixer", "topbar.ai"})
        for (const bool chinese : {false, true}) {
            r.ui.chinese = chinese;
            r.frames(2);
            INFO(id << (chinese ? " in Chinese" : " in English"));
            r.hover(id);
            const std::string text = r.find(id)->hintText();
            CHECK_FALSE(text.empty());
            // At most four parts, or it does not fit.
            std::size_t parts = 1;
            for (auto at = text.find(" · "); at != std::string::npos; at = text.find(" · ", at + 1)) ++parts;
            CHECK(parts <= 4);
        }
}

TEST_CASE("a hint that has no room in its line is left to the status bar") {
    for (const int width : {1720, 900}) {
        INFO("window " << width);
        Rig r(width);
        View thing(r.ui);
        r.root.addAndMakeVisible(thing);
        thing.setBounds(200, 400, 100, 50);
        thing.hint = "Tempo";
        r.input->move(250.0f, 425.0f);
        r.frames(2);
        const bool there = r.shows("topbar.hint");
        CHECK(r.ui.hint == "Tempo");
        CHECK(r.ui.hintCut == !there);
        for (int i = 0; i < 40; ++i) thing.hint += " · Drag to change";
        r.frames(2);
        CHECK(r.ui.hintCut);
        r.input->move(250.0f, 600.0f);
        r.frames(2);
        CHECK(r.ui.hint.empty());
        CHECK(r.ui.hintCut == !there);
    }
}

TEST_CASE("the logo indicates transport and inactivity") {
    Rig r;
    r.addTrack("Lead");
    using Mood = BrandAnimation::Mood;
    CHECK(r.bar->logo().mood() == Mood::idle);

    REQUIRE(r.session->run("transport_play"));
    r.play(0.1);
    CHECK(r.bar->logo().mood() == Mood::playing);
    REQUIRE(r.session->run("transport_stop"));
    r.play(0.1);
    REQUIRE(r.session->run("transport_stop"));

    REQUIRE(r.session->run("transport_record"));
    r.play(0.1);
    CHECK(r.bar->logo().mood() == Mood::recording);
    REQUIRE(r.session->run("transport_stop"));
    r.play(0.1);
    REQUIRE(r.session->run("transport_stop"));

    // Nobody does anything for some minutes.
    r.ui.hovered = nullptr;
    for (int i = 0; i < 300; ++i) r.frame(1.0, true);
    CHECK(r.bar->logo().mood() == Mood::sleeping);
    r.hover("transport.play");
    r.frames(2);
    CHECK(r.bar->logo().mood() != Mood::sleeping);

    // A click calls the assistant, the other mouse button does not.
    int calls = 0;
    r.ui.askAi = [&](const Json&, const std::string&) { ++calls; };
    r.click("topbar.cat");
    CHECK(calls == 1);
    r.rightClick("topbar.cat");
    CHECK(calls == 1);
    r.ui.askAi = nullptr;

    // The tile keeps the same optical size at every DPI and its edges land on whole pixels.
    for (const float scale : {1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f, 3.0f}) {
        const auto fit = NoteLogo::fit(scale, 36.0f);
        const float pixels = fit * scale;
        INFO(scale);
        CHECK(pixels == Approx(std::round(pixels)));
        CHECK(fit == Approx(32.0f));
        CHECK(NoteLogo::fit(scale, 23.0f) <= 23.0f);
    }
}

TEST_CASE("the bar rests when nothing happens") {
    Rig r;
    r.addTrack("Lead");
    r.settle();
    CHECK_FALSE(r.frame());
    for (int i = 0; i < 24; ++i) r.bar->poll();
    CHECK_FALSE(r.ui.frameRequested);
    REQUIRE(r.session->run("transport_play"));                      // an AI may do that; nobody touched the window
    r.engine().pump(4800);
    r.bar->poll();
    CHECK(r.ui.frameRequested);
}

TEST_CASE("what changes on its own lights up, and tracks that go away do no harm") {
    Rig r;
    const TrackId t = r.addTrack("Lead");
    REQUIRE(r.session->run("track_solo", {{"track", t.str()}, {"on", true}}));
    r.settle();
    REQUIRE(r.doc().edit(EditInfo("Faster", Actor::ai("Claude")), [](Project& p) -> Result<void> { p.tempo.front().bpm = 140.0; return {}; }));
    CHECK(r.frame());                                       // the light asks for frames
    CHECK(r.settle() > 20);
    REQUIRE(r.session->run("track_remove", {{"track", t.str()}}));
    r.settle();
    CHECK_FALSE(r.find("topbar.clear_solo")->isEnabled());
}
