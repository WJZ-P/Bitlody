// The values in the display: dragging, typing, tapping, and what that means for undo.
#include "Rig.h"

#include "core/Edit.h"

#include <cmath>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

constexpr Tick kBar = kTicksPerBeat * 4;

double bpm(Rig& r) { return r.song().tempo.front().bpm; }

// Double click into a value, type, Return.
void enter(Rig& r, const std::string& id, const std::string& text) {
    r.click(id, {}, 2);
    r.frames(1);
    REQUIRE(r.shows(id + ".entry"));
    r.type(text);
    r.key("enter");
    r.frames(1);
}

}  // namespace

TEST_CASE("dragging the tempo: whole numbers, decimals, one undo step") {
    Rig r;
    const auto steps = r.steps();
    r.drag("display.tempo", 14.0f, 40.0f);                  // ten steps of four units
    CHECK(bpm(r) == Approx(130.0));
    CHECK(r.steps() == steps + 1);
    r.drag("display.tempo", 14.0f, -20.0f);
    CHECK(bpm(r) == Approx(125.0));
    CHECK(r.steps() == steps + 2);                          // another gesture is another step
    r.drag("display.tempo", 56.0f, 20.0f);                  // the decimals
    CHECK(bpm(r) == Approx(125.05));
    r.drag("display.tempo", 14.0f, 12.0f, juce::ModifierKeys::shiftModifier);
    CHECK(bpm(r) == Approx(125.35));
    REQUIRE(r.doc().undo());
    CHECK(bpm(r) == Approx(125.05));
    r.drag("display.tempo", 14.0f, -4000.0f);
    CHECK(bpm(r) == 10.0);
}

TEST_CASE("a drag of the tempo can be taken back while it lasts") {
    Rig r;
    const auto steps = r.steps();
    r.drag("display.tempo", 14.0f, 40.0f, {}, false);
    CHECK(bpm(r) == Approx(130.0));
    r.key("esc");
    CHECK(bpm(r) == Approx(120.0));
    CHECK(r.steps() == steps);
    const RectF at = r.where("display.tempo");
    r.input->drag(at.x + 14.0f, at.y - 100.0f);             // the hand goes on; nothing happens any more
    r.input->release(at.x + 14.0f, at.y - 100.0f);
    CHECK(bpm(r) == Approx(120.0));

    // The same when an AI changes the song in the middle of it: only the tempo goes back.
    r.drag("display.tempo", 14.0f, 40.0f, {}, false);
    REQUIRE(r.doc().edit(EditInfo("Rename", Actor::ai("Claude")), [](Project& p) -> Result<void> { p.name = "Night"; return {}; }));
    r.key("esc");
    CHECK(bpm(r) == Approx(120.0));
    CHECK(r.song().name == "Night");
    r.input->release(at.x + 14.0f, at.y);

    // Up, down again to where it began, and then taken back: there is no step that does nothing.
    const auto before = r.steps();
    r.drag("display.tempo", 14.0f, 40.0f, {}, false);
    r.input->drag(at.x + 14.0f, at.y + 16.0f);
    CHECK(bpm(r) == Approx(120.0));
    r.key("esc");
    CHECK(r.steps() == before);
    CHECK(bpm(r) == Approx(120.0));
}

TEST_CASE("a tempo change that somebody removes during the drag stays away") {
    Rig r;
    REQUIRE(r.session->run("tempo_set", {{"bpm", 90}, {"at", "3"}}));
    r.engine().setPosition(2 * kBar);
    r.frames(2);
    r.drag("display.tempo", 14.0f, 20.0f, {}, false);
    REQUIRE(r.song().tempo.size() == 2);
    CHECK(r.song().tempo[1].bpm == Approx(95.0));
    REQUIRE(r.doc().edit(EditInfo("Even tempo", Actor::ai("Claude")), [](Project& p) -> Result<void> { p.tempo.pop_back(); return {}; }));
    const RectF at = r.where("display.tempo");
    r.input->drag(at.x + 14.0f, at.y - 60.0f);
    r.frames(1);
    r.key("esc");
    r.input->release(at.x + 14.0f, at.y - 60.0f);
    CHECK(r.song().tempo.size() == 1);
    CHECK(bpm(r) == Approx(120.0));
}

TEST_CASE("the wheel changes values only together with Alt") {
    constexpr float kNotch = 120.0f / 256.0f;               // as JUCE reports one on Windows
    Rig r;
    const RectF at = r.where("display.tempo");
    r.input->move(at.x + 14.0f, at.y + 14.0f);
    r.input->wheel(at.x + 14.0f, at.y + 14.0f, 0.0f, kNotch);
    CHECK(bpm(r) == 120.0);
    const auto steps = r.steps();
    for (int i = 0; i < 3; ++i) r.input->wheel(at.x + 14.0f, at.y + 14.0f, 0.0f, kNotch, juce::ModifierKeys::altModifier);
    CHECK(bpm(r) == Approx(123.0));
    CHECK(r.steps() == steps + 1);
    r.frames(60);                                           // the gesture is over
    r.input->wheel(at.x + 14.0f, at.y + 14.0f, 0.0f, kNotch, juce::ModifierKeys::altModifier);
    r.frames(60);
    CHECK(r.steps() == steps + 2);
}

TEST_CASE("typing a tempo") {
    Rig r;
    enter(r, "display.tempo", "98.5");
    CHECK(bpm(r) == 98.5);
    CHECK_FALSE(r.shows("display.tempo.entry"));
    enter(r, "display.tempo", "x2");
    CHECK(bpm(r) == 197.0);

    // What cannot be read stays in the field.
    r.click("display.tempo", {}, 2);
    r.type("fast");
    r.key("enter");
    CHECK(r.shows("display.tempo.entry"));
    r.key("esc");
    r.frames(1);
    CHECK_FALSE(r.shows("display.tempo.entry"));
    CHECK(bpm(r) == 197.0);

    // Opened and confirmed without a change: nothing to undo.
    const auto steps = r.steps();
    r.click("display.tempo", {}, 2);
    r.key("enter");
    CHECK(r.steps() == steps);

    // The shortcut opens the same field.
    REQUIRE(r.bar->actionFor("transport.edit_tempo"));
    r.bar->actionFor("transport.edit_tempo")();
    CHECK(r.shows("display.tempo.entry"));
    r.key("tab");
    CHECK(r.shows("display.meter.entry"));
    r.key("esc");
}

TEST_CASE("tapping the tempo") {
    TapTempo tap;
    CHECK_FALSE(tap.tap(10.0));
    CHECK(tap.tap(10.5) == 120.0);
    for (int i = 2; i < 12; ++i) CHECK(*tap.tap(10.0 + 0.5 * i + (i % 2 == 0 ? 0.01 : 0.0)) == Approx(120.0).margin(2.5));
    CHECK_FALSE(tap.tap(30.0));                             // a pause starts over
    CHECK(tap.tap(30.6) == 100.0);
    CHECK_FALSE(tap.tap(30.61));                            // one press that arrived twice

    Rig r;
    const auto steps = r.steps();
    const RectF at = r.where("display.tempo");
    for (int i = 0; i < 5; ++i) {
        r.input->click(at.x + 14.0f, at.y + 33.0f);         // on the label
        r.frame(0.4);                                       // 150 BPM
    }
    CHECK(bpm(r) == Approx(150.0));
    CHECK(r.steps() == steps + 1);
    for (int i = 0; i < 180; ++i) r.frame();                // three seconds later
    for (int i = 0; i < 3; ++i) {
        r.input->click(at.x + 14.0f, at.y + 33.0f);
        r.frame(0.6);
    }
    CHECK(bpm(r) == Approx(100.0));
    CHECK(r.steps() == steps + 2);
}

TEST_CASE("the tempo at the playhead is the one that is edited") {
    Rig r;
    r.addTrack("Lead");
    REQUIRE(r.session->run("tempo_set", {{"bpm", 90}, {"at", "5"}}));
    REQUIRE(r.song().tempo.size() == 2);
    r.engine().setPosition(5 * kBar);
    r.frames(2);
    r.hover("display.tempo");
    CHECK(r.hint().find("90.00") != std::string::npos);
    CHECK(r.hint().find("bar 5") != std::string::npos);
    r.drag("display.tempo", 14.0f, 20.0f);
    CHECK(r.song().tempo[0].bpm == 120.0);
    CHECK(r.song().tempo[1].bpm == Approx(95.0));
    CHECK(r.song().tempo[1].pos == 4 * kBar);

    // The playhead moves on to another tempo while the hand still holds this one.
    r.engine().setPosition(5 * kBar);
    r.drag("display.tempo", 14.0f, 20.0f, {}, false);
    r.engine().setPosition(0);
    const RectF at = r.where("display.tempo");
    r.input->drag(at.x + 14.0f, at.y + 16.0f - 40.0f);
    r.input->release(at.x + 14.0f, at.y + 16.0f - 40.0f);
    CHECK(r.song().tempo[0].bpm == 120.0);
    CHECK(r.song().tempo[1].bpm == Approx(105.0));
}

TEST_CASE("the position: every part has its own step") {
    Rig r;
    r.addTrack("Lead");
    const auto tick = [&] { return static_cast<Tick>(std::llround(r.engine().transport().tick)); };
    r.drag("display.position", 12.0f, 16.0f);               // four bars
    CHECK(tick() == 4 * kBar);
    r.frames(2);
    r.drag("display.position", 30.0f, 8.0f);                // two beats
    CHECK(tick() == 4 * kBar + 2 * kTicksPerBeat);
    r.frames(2);
    r.drag("display.position", 12.0f, -400.0f);
    CHECK(tick() == 0);
    enter(r, "display.position", "17.3");
    CHECK(tick() == 16 * kBar + 2 * kTicksPerBeat);
    enter(r, "display.time", "1:00");
    CHECK(tick() == 120 * kTicksPerBeat);
    r.click("display.position", juce::ModifierKeys::altModifier);
    CHECK(tick() == 0);
    CHECK(r.steps() == r.doc().history().size());

    // Taken back with Esc.
    r.engine().setPosition(2 * kBar);
    r.frames(1);
    r.drag("display.position", 12.0f, 40.0f, {}, false);
    CHECK(tick() == 12 * kBar);
    r.key("esc");
    CHECK(tick() == 2 * kBar);
}

TEST_CASE("the time moves from one tenth to the next at any tempo") {
    Rig r;
    REQUIRE(r.session->run("tempo_set", {{"bpm", 97.3}}));                          // a tenth is no whole number of ticks
    const auto shown = [&] { return std::string(clockText(TempoMap(r.song()).ticksToSeconds(r.engine().transport().tick)).view()); };
    for (int tenth = 1; tenth <= 25; ++tenth) {
        r.drag("display.time", 64.0f, 4.0f);
        CHECK(shown() == "0:0" + std::to_string(tenth / 10) + "." + std::to_string(tenth % 10));
    }
    for (int tenth = 24; tenth >= 0; --tenth) {
        r.drag("display.time", 64.0f, -4.0f);
        CHECK(shown() == "0:0" + std::to_string(tenth / 10) + "." + std::to_string(tenth % 10));
    }
}

TEST_CASE("bars and time change places, and stay so") {
    Rig r;
    const RectF at = r.where("display.position");
    r.input->move(at.x + 14.0f, at.y + 33.0f);
    r.input->click(at.x + 14.0f, at.y + 33.0f);
    CHECK(r.session->settings().get(TopBar::kClockFirst, false));
    r.input->click(at.x + 14.0f, at.y + 33.0f);
    CHECK_FALSE(r.session->settings().get(TopBar::kClockFirst, true));
}

TEST_CASE("choosing and typing a meter") {
    Rig r;
    r.click("display.meter");
    r.frames(20);
    REQUIRE(r.shows("meter_picker"));
    REQUIRE(r.shows("meter_picker.text"));
    r.type("7/8");
    r.key("enter");
    r.settle();
    CHECK(r.song().meters.front().num == 7);
    CHECK(r.song().meters.front().den == 8);
    CHECK_FALSE(r.shows("meter_picker"));
}

TEST_CASE("choosing a key is one step, however often one changes one's mind") {
    Rig r;
    const auto steps = r.steps();
    r.click("display.key");
    r.frames(20);
    REQUIRE(r.shows("key_picker"));
    const RectF keys = r.where("key_picker.root");
    for (const float x : {0.05f, 0.35f, 0.65f}) r.input->click(keys.x + keys.w * x, keys.y + keys.h * 0.85f);
    CHECK(r.song().key.root != 0);
    CHECK(r.steps() == steps + 1);
    r.key("esc");
    r.settle();
    REQUIRE(r.doc().undo());
    CHECK(r.song().key.root == 0);

    enter(r, "display.tempo", "120");
    r.click("display.key");
    r.frames(20);
    r.type("F# dorian");
    r.key("enter");
    r.settle();
    CHECK(r.song().key.root == 6);
    CHECK(r.song().key.scale == "dorian");
}

TEST_CASE("the menus of the values") {
    Rig r;
    r.addTrack("Lead");
    for (const char* id : {"display.position", "display.time", "display.tempo", "display.meter", "display.key"}) {
        INFO(id);
        r.rightClick(id);
        r.frames(5);
        CHECK(r.ui.overlay->isOpenFor(*r.find(id)));
        r.key("esc");
        r.settle();
    }
}
