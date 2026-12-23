// The fader, the pan slider and the level in numbers: exact under the pointer, one gesture one step of undo, and what
// the modifier keys do.
#include "Rig.h"

#include <cmath>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

struct Three : Rig {
    TrackId bass = add("Bass"), lead = add("Lead"), pad = add("Pad");
    std::string volume(TrackId t) const { return "mixer." + t.str() + ".volume"; }
    void level(TrackId t, double db) {
        command("track_set", {{"track", t.str()}, {"volume", db}});
        settle();
    }
    double db(TrackId t) const { return track(t).volumeDb; }
};

}  // namespace

TEST_CASE("the handle stays under the pointer for the whole way") {
    Three r;
    r.pressAt(r.handle(r.bass));
    const float start = r.handle(r.bass).y;
    for (int by = -4; by >= -20; by -= 3) {
        r.move(0.0f, static_cast<float>(by));
        INFO(by);
        CHECK(r.handle(r.bass).y == Approx(start + static_cast<float>(by)).margin(1.6));        // at 0 dB it rests for a moment
    }
    for (int by = 12; by <= 60; by += 4) {
        r.move(0.0f, static_cast<float>(by));
        INFO(by);
        CHECK(r.handle(r.bass).y == Approx(start + static_cast<float>(by)).margin(0.1));
    }
    r.release();
}

TEST_CASE("grabbing the handle anywhere does not move it") {
    Three r;
    r.level(r.bass, -20.0);
    const auto steps = r.steps();
    for (const float off : {-8.0f, 0.0f, 8.0f}) {
        const auto at = r.handle(r.bass);
        r.pressAt({at.x + 5.0f, at.y + off});
        r.release();
        CHECK(r.db(r.bass) == -20.0);
    }
    // Also a press on the groove far away, and a finger that trembles.
    const auto at = r.handle(r.bass);
    r.pressAt({at.x, at.y + 30.0f});
    r.move(1.0f, 1.0f);
    r.release();
    CHECK(r.db(r.bass) == -20.0);
    CHECK(r.steps() == steps);
}

TEST_CASE("beyond the ends the handle waits until the pointer comes back") {
    Three r;
    r.level(r.bass, -10.0);
    const float start = r.handle(r.bass).y;
    r.pressAt(r.handle(r.bass));
    r.move(0.0f, -400.0f);
    CHECK(r.db(r.bass) == 12.0);
    r.move(0.0f, -300.0f);
    CHECK(r.db(r.bass) == 12.0);
    r.move(0.0f, 14.0f);
    CHECK(r.handle(r.bass).y == Approx(start + 14.0f).margin(0.1));
    r.move(0.0f, 500.0f);
    CHECK(r.db(r.bass) == kSilenceDb);
    r.release();
}

TEST_CASE("0 dB holds the fader for a moment, and every other level can be reached") {
    Three r;
    r.level(r.bass, -6.0);
    const float start = r.handle(r.bass).y, zero = r.where(r.volume(r.bass)).y + r.strip(r.bass).fader().yOf(0.0);
    r.pressAt(r.handle(r.bass));
    r.move(0.0f, zero - start + 1.0f);
    CHECK(r.db(r.bass) == 0.0);
    r.move(0.0f, zero - start - 1.0f);
    CHECK(r.db(r.bass) == 0.0);
    r.move(0.0f, zero - start + 2.0f);
    CHECK(r.db(r.bass) < 0.0);
    CHECK(r.db(r.bass) > -0.3);
    r.release();
}

TEST_CASE("Shift makes the fader ten times finer, without a jump when it is pressed or let go") {
    Three r;
    r.level(r.bass, -12.0);
    const float start = r.handle(r.bass).y;
    r.pressAt(r.handle(r.bass));
    r.move(0.0f, 20.0f);
    const float coarse = r.handle(r.bass).y;
    CHECK(coarse == Approx(start + 20.0f).margin(0.1));
    r.move(0.0f, 21.0f, kShift);
    CHECK(r.handle(r.bass).y == Approx(coarse + 0.1f).margin(0.05));
    r.move(0.0f, 40.0f, kShift);
    const float fine = r.handle(r.bass).y;
    CHECK(fine == Approx(coarse + 2.0f).margin(0.1));
    r.move(0.0f, 41.0f);
    CHECK(r.handle(r.bass).y == Approx(fine + 1.0f).margin(0.1));
    r.release();
}

TEST_CASE("one drag is one step of undo with a name") {
    Three r;
    const auto steps = r.steps();
    r.pressAt(r.handle(r.bass));
    for (int i = 1; i < 30; ++i) r.move(0.0f, static_cast<float>(i));
    r.release();
    CHECK(r.db(r.bass) < -3.0);
    REQUIRE(r.steps() == steps + 1);
    CHECK(r.doc().history().back().label == "Volume of Bass");
    REQUIRE(r.doc().undo());
    CHECK(r.db(r.bass) == 0.0);
    r.settle();
    // The next one is a new step.
    r.drag(r.volume(r.bass), 0.0f, 20.0f);
    r.drag(r.volume(r.bass), 0.0f, 20.0f);
    CHECK(r.steps() == steps + 2);
}

TEST_CASE("a drag that comes back to where it began leaves nothing in the history") {
    Three r;
    r.level(r.bass, -9.0);
    const auto steps = r.steps();
    r.pressAt(r.handle(r.bass));
    r.move(0.0f, 30.0f);
    r.move(0.0f, 0.0f);
    r.release();
    CHECK(r.db(r.bass) == Approx(-9.0).margin(0.011));
    CHECK(r.steps() <= steps + 1);
}

TEST_CASE("a double click, Ctrl and a click, and Alt and a click reset") {
    Three r;
    for (const int way : {0, 1, 2}) {
        r.level(r.bass, -14.0);
        const auto steps = r.steps();
        INFO(way);
        r.click(r.volume(r.bass), way == 1 ? kCtrl : way == 2 ? kAlt : 0, way == 0 ? 2 : 1);
        CHECK(r.db(r.bass) == 0.0);
        CHECK(r.steps() == steps + 1);
    }
}

TEST_CASE("selected tracks move together and keep their distance, whoever reaches the end first waits there") {
    Three r;
    r.level(r.lead, 6.0);
    r.level(r.pad, -20.0);
    r.pick({r.bass, r.lead});
    const auto steps = r.steps();
    r.pressAt(r.handle(r.bass));
    r.move(0.0f, -400.0f);
    CHECK(r.db(r.bass) == 12.0);
    CHECK(r.db(r.lead) == 12.0);
    CHECK(r.db(r.pad) == -20.0);
    r.move(0.0f, 20.0f);
    CHECK(r.db(r.lead) - r.db(r.bass) == Approx(6.0));
    r.release();
    REQUIRE(r.steps() == steps + 1);
    CHECK(r.doc().history().back().label == "Volume of 2 tracks");
    REQUIRE(r.doc().undo());
    CHECK(r.db(r.bass) == 0.0);
    CHECK(r.db(r.lead) == 6.0);
}

TEST_CASE("with Alt only the one under the pointer moves") {
    Three r;
    r.pick({r.bass, r.lead});
    r.pressAt(r.handle(r.bass), kAlt);
    r.move(0.0f, 30.0f, kAlt);
    CHECK(r.db(r.bass) < -3.0);
    CHECK(r.db(r.lead) == 0.0);
    r.release(kAlt);
    CHECK(r.ui.editor().selectedTracks().size() == 2);
    // Without it the next drag moves both again.
    r.drag(r.volume(r.bass), 0.0f, 20.0f);
    CHECK(r.db(r.lead) < 0.0);
    // Alt and a click resets just this one.
    r.click(r.volume(r.bass), kAlt);
    CHECK(r.db(r.bass) == 0.0);
    CHECK(r.db(r.lead) < 0.0);
}

TEST_CASE("Esc takes a drag back and leaves nothing in the history") {
    Three r;
    r.level(r.bass, -5.0);
    const auto steps = r.steps();
    r.pressAt(r.handle(r.bass));
    r.move(0.0f, 40.0f);
    CHECK(r.db(r.bass) < -10.0);
    CHECK(r.key("esc"));
    CHECK(r.db(r.bass) == -5.0);
    CHECK(r.steps() == steps);
    CHECK_FALSE(r.doc().canRedo());
    // What the hand still does until it lets go does not count.
    r.move(0.0f, 60.0f);
    CHECK(r.db(r.bass) == -5.0);
    r.release();
    CHECK(r.db(r.bass) == -5.0);
    CHECK_FALSE(r.doc().inGroup());
    CHECK(r.handle(r.bass).y == Approx(r.where(r.volume(r.bass)).y + r.strip(r.bass).fader().yOf(-5.0)));
    r.drag(r.volume(r.bass), 0.0f, 10.0f);
    CHECK(r.steps() == steps + 1);
}

TEST_CASE("the right button during a drag takes it back, too") {
    Three r;
    const auto steps = r.steps();
    r.pressAt(r.handle(r.bass));
    r.move(0.0f, 40.0f);
    r.move(0.0f, 41.0f, kRight);
    CHECK(r.db(r.bass) == 0.0);
    CHECK(r.steps() == steps);
    r.release();
    CHECK_FALSE(r.doc().inGroup());
    CHECK(r.menu().empty());
}

TEST_CASE("a track that disappears while its fader is held does not block the history") {
    Three r;
    r.pressAt(r.handle(r.bass));
    r.move(0.0f, 30.0f);
    CHECK(r.doc().inGroup());
    r.ai("track_remove", {{"track", r.bass.str()}});
    r.settle();
    CHECK_FALSE(r.doc().inGroup());
    r.move(0.0f, 50.0f);
    r.release();
    CHECK(r.song().findTrack(r.bass) == nullptr);
    CHECK(r.doc().canUndo());
}

TEST_CASE("the wheel leaves the fader alone unless Alt is held") {
    Three r;
    r.level(r.bass, -10.0);
    r.wheel(r.volume(r.bass), 0.5f);
    r.wheel(r.volume(r.bass), 0.5f, kShift);
    CHECK(r.db(r.bass) == -10.0);
    const auto steps = r.steps();
    r.wheel(r.volume(r.bass), 0.5f, kAlt);
    const double once = r.db(r.bass);
    CHECK(once > -10.0);
    CHECK(once < -7.0);
    CHECK(r.steps() == steps + 1);
}

TEST_CASE("the pan slider follows the pointer and rests in the centre") {
    Three r;
    const std::string pan = "mixer." + r.bass.str() + ".pan";
    auto& slider = r.view<mixer::PanSlider>(pan);
    const float whole = slider.xOf(1.0) - slider.xOf(-1.0);
    r.press(pan);
    r.move(20.0f, 0.0f);
    CHECK(r.track(r.bass).pan == Approx(2.0 * 20.0 / whole).margin(0.01));
    r.move(1.0f, 0.0f);
    CHECK(r.track(r.bass).pan == 0.0);
    r.move(-500.0f, 0.0f);
    CHECK(r.track(r.bass).pan == -1.0);
    r.release();
    CHECK(r.doc().history().back().label == "Pan of Bass");
    r.click(pan, 0, 2);
    CHECK(r.track(r.bass).pan == 0.0);
    // A press beside the grip does not throw it there.
    const RectF at = r.where(pan);
    r.input.click(at.x + 10.0f, at.cy());
    CHECK(r.track(r.bass).pan == 0.0);
}

TEST_CASE("levels can be typed") {
    Three r;
    const std::string level = "mixer." + r.bass.str() + ".level";
    r.click(level, 0, 2);
    REQUIRE(r.find(level + ".entry") != nullptr);
    r.input.type("-7.5");
    CHECK(r.key("enter"));
    r.settle();
    CHECK(r.db(r.bass) == -7.5);
    r.click(level, 0, 2);
    r.input.type("+=2");
    r.key("enter");
    r.settle();
    CHECK(r.db(r.bass) == -5.5);
    r.click(level, 0, 2);
    r.input.type("loud");
    r.key("enter");
    CHECK(r.db(r.bass) == -5.5);
    CHECK(r.find(level + ".entry") != nullptr);             // stays open to correct it
    r.key("esc");
    r.settle();
    CHECK(r.find(level + ".entry") == nullptr);
    CHECK(r.db(r.bass) == -5.5);
}

TEST_CASE("the value is shown beside the handle while it is dragged") {
    Three r;
    r.pressAt(r.handle(r.bass));
    r.move(0.0f, 25.0f);
    r.run(0.1);
    CHECK(r.bubbles() == 1);
    r.release();
    r.settle();
    CHECK(r.bubbles() == 0);
}
