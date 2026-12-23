// The lanes below the notes: velocity, chance and controllers.
#include "Rig.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;
using roll::LaneKind;

namespace {

roll::Lane& lane(Rig& r, std::size_t index = 0) { return *r.panel->lanes().lanes().at(index); }

// Where the start of this position and this value are, in the window.
gfx::Point spot(Rig& r, double tick, double value, std::size_t index = 0) {
    const RectF a = lane(r, index).areaIn(r.root);
    const LaneKind kind = lane(r, index).kind;
    const float t = static_cast<float>((value - kind.low()) / (kind.high() - kind.low()));
    return {r.at(tick, 60).x + 2.0f, a.bottom() - 4.0f - (a.h - 12.0f) * t};
}

std::vector<int> velocities(const Rig& r) {
    std::vector<int> out;
    for (const auto& n : r.notes()) out.push_back(n.velocity);
    return out;
}

std::string controls(const Rig& r, int kind) {
    std::string out;
    for (const auto& c : r.clip().midi->controls)
        if (c.kind == kind) out += (out.empty() ? "" : " ") + std::to_string(c.pos) + "=" + std::to_string(c.value);
    return out;
}

int valueAt(const Rig& r, int kind, Tick at) {
    int value = -1;
    for (const auto& c : r.clip().midi->controls)
        if (c.kind == kind && c.pos <= at) value = c.value;
    return value;
}

}  // namespace

TEST_CASE("a drag through the velocity lane sets each note to the height of the pointer") {
    Rig r(1200, 560);
    r.open({{0, kStep, 60}, {4 * kStep, kStep, 62}, {8 * kStep, kStep, 64}});
    lane(r).height = 200;
    r.panel->resized();
    r.settle();
    const auto before = r.steps();
    r.drag(spot(r, 0, 40), spot(r, 8 * kStep, 120));
    const auto v = velocities(r);
    CHECK(std::abs(v[0] - 40) <= 1);
    CHECK(std::abs(v[1] - 80) <= 3);
    CHECK(std::abs(v[2] - 120) <= 1);
    CHECK(r.steps() == before + 1);
    SECTION("with Ctrl all get the height of the press") {
        r.drag(spot(r, 0, 60), spot(r, 8 * kStep, 100), kCtrl);
        for (const int now : velocities(r)) CHECK(std::abs(now - 60) <= 1);
    }
    SECTION("with Alt they lie on a line, however crooked the way is") {
        r.press(spot(r, 0, 20), kAlt);
        r.move(spot(r, 4 * kStep, 120), kAlt);
        r.move(spot(r, 8 * kStep, 100), kAlt);
        r.release(kAlt);
        const auto now = velocities(r);
        CHECK(std::abs(now[0] - 20) <= 1);
        CHECK(std::abs(now[1] - 60) <= 2);
        CHECK(std::abs(now[2] - 100) <= 1);
    }
    SECTION("Alt-click puts one back to normal") {
        r.click(spot(r, 4 * kStep, 30), kAlt);
        CHECK(velocities(r)[1] == 100);
        CHECK(std::abs(velocities(r)[0] - 40) <= 1);
    }
    SECTION("only the selected ones when several are") {
        r.select({0, 1});
        r.drag(spot(r, 0, 90), spot(r, 8 * kStep, 90));
        CHECK(std::abs(velocities(r)[0] - 90) <= 1);
        CHECK(std::abs(velocities(r)[1] - 90) <= 1);
        CHECK(std::abs(velocities(r)[2] - 120) <= 1);
    }
    SECTION("Esc puts all of them back") {
        const auto old = velocities(r);
        const auto steps = r.steps();
        r.press(spot(r, 0, 10));
        r.move(spot(r, 8 * kStep, 10));
        CHECK(velocities(r) != old);
        CHECK(r.key("esc"));
        r.release();
        CHECK(velocities(r) == old);
        CHECK(r.steps() == steps);
    }
    SECTION("the wheel with Alt") {
        const int old = velocities(r)[1];
        r.wheel(spot(r, 4 * kStep, 60), 0.0f, 1.0f, kAlt);
        CHECK(velocities(r)[1] == old + 5);
        CHECK(r.doc().canUndo());
    }
}

TEST_CASE("the note that sounds under the pointer is meant when there is no stem close by") {
    Rig r;
    r.open({{0, 8 * kStep, 60}, {0, 8 * kStep, 64}, {8 * kStep, kStep, 62}});
    r.click(spot(r, 5.0 * kStep, 50));
    CHECK(std::abs(velocities(r)[0] - 50) <= 2);
    CHECK(std::abs(velocities(r)[1] - 50) <= 2);             // the whole chord
    CHECK(velocities(r)[2] == 100);
    r.select({0});
    r.click(spot(r, 5.0 * kStep, 110));
    CHECK(std::abs(velocities(r)[0] - 110) <= 2);
    CHECK(std::abs(velocities(r)[1] - 50) <= 2);             // but only the selected one of it
}

TEST_CASE("chance has a lane of its own") {
    Rig r;
    r.open({{0, kStep, 60}, {4 * kStep, kStep, 62}});
    r.panel->lanes().show({LaneKind::chance});
    r.settle();
    REQUIRE(r.panel->lanes().lanes().size() == 2);
    r.click(spot(r, 0, 50, 1));
    CHECK(std::abs(r.notes()[0].chance - 50) <= 3);
    CHECK(r.notes()[0].velocity == 100);
    CHECK(r.notes()[1].chance == 100);
}

TEST_CASE("controllers are drawn freely, as lines and as curves, and erased") {
    Rig r(1200, 600);
    r.open({{0, kStep, 60}});
    r.panel->lanes().show({1});
    lane(r, 1).height = 160;
    r.panel->resized();
    r.settle();
    REQUIRE(lane(r, 1).kind.id == 1);
    const auto before = r.steps();
    r.drag(spot(r, 0, 0, 1), spot(r, 16 * kStep, 120, 1));
    CHECK(r.steps() == before + 1);
    CHECK(valueAt(r, 1, 8 * kStep) > 45);
    CHECK(valueAt(r, 1, 8 * kStep) < 75);
    CHECK(valueAt(r, 1, 17 * kStep) > 112);
    int last = -1;
    for (const auto& c : r.clip().midi->controls) {
        CHECK(c.kind == 1);
        CHECK(c.value > last);                               // no repeated values
        last = c.value;
    }
    SECTION("a line replaces what lies between its ends, and behind it everything is as before") {
        const int after = valueAt(r, 1, 14 * kStep);
        lane(r, 1).shape = roll::LaneShape::line;
        r.press(spot(r, 4 * kStep, 100, 1));
        r.move(spot(r, 10 * kStep, 20, 1));
        r.move(spot(r, 12 * kStep, 60, 1));
        r.release();
        CHECK(std::abs(valueAt(r, 1, 8 * kStep) - 80) <= 4);
        CHECK(valueAt(r, 1, 14 * kStep) == after);
        CHECK(valueAt(r, 1, 2 * kStep) < 25);
    }
    SECTION("a curve starts slowly") {
        lane(r, 1).shape = roll::LaneShape::curve;
        r.drag(spot(r, 0, 0, 1), spot(r, 16 * kStep, 120, 1));
        CHECK(valueAt(r, 1, 8 * kStep) < 40);
        CHECK(valueAt(r, 1, 8 * kStep) > 20);
    }
    SECTION("the right button erases") {
        r.drag(spot(r, 4 * kStep, 60, 1), spot(r, 40 * kStep, 60, 1), kRight);
        CHECK(valueAt(r, 1, 60 * kStep) < 45);
        for (const auto& c : r.clip().midi->controls) CHECK(c.pos <= 4 * kStep + 60);
    }
    SECTION("Esc") {
        const auto old = controls(r, 1);
        r.press(spot(r, 0, 100, 1));
        r.move(spot(r, 12 * kStep, 100, 1));
        r.key("esc");
        r.release();
        CHECK(controls(r, 1) == old);
    }
    SECTION("the menu clears it") {
        r.click(gfx::Point{r.where("roll.lanes").x + 20.0f, lane(r, 1).areaIn(r.root).y + 10.0f});
        r.choose("Delete its values");
        CHECK(r.clip().midi->controls.empty());
    }
}

TEST_CASE("bends grow from the middle and a reset leaves nothing behind") {
    Rig r(1200, 600);
    r.open({{0, kStep, 60}});
    r.panel->lanes().show({ControlPoint::pitchBend});
    lane(r, 1).height = 200;
    r.panel->resized();
    r.settle();
    r.click(spot(r, 4 * kStep, 12288, 1));
    CHECK(std::abs(valueAt(r, ControlPoint::pitchBend, 5 * kStep) - 12288) < 120);
    r.click(spot(r, 4 * kStep, 3000, 1), kAlt);
    CHECK(controls(r, ControlPoint::pitchBend).empty());
}

TEST_CASE("in a loop a lane is drawn within one pass") {
    Rig r;
    const ClipId clip = r.addClip(r.addTrack(), 0, 1, {{0, kStep, 60}});
    r.command("clip_loop", {{"clip", clip.str()}, {"length", "1 bar"}, {"end", "4"}});
    r.show(clip);
    r.panel->lanes().show({1});
    r.settle();
    r.drag(spot(r, kBar + 4 * kStep, 100, 1), spot(r, 2 * kBar + 8 * kStep, 100, 1));
    for (const auto& c : r.clip().midi->controls) {
        CHECK(c.pos >= 4 * kStep - 60);
        CHECK(c.pos < kBar);
    }
    CHECK_FALSE(r.clip().midi->controls.empty());
}

TEST_CASE("lanes are added, replaced, resized, closed and remembered") {
    Rig r(900, 700);                                         // room for all of them
    r.open({{0, kStep, 60}});
    const auto title = [&](std::size_t i) { return gfx::Point{r.where("roll.lanes").x + 20.0f, lane(r, i).areaIn(r.root).y + 10.0f}; };
    r.click(title(0));
    const auto list = r.menu();
    REQUIRE(Rig::item(list, "Add a lane") != nullptr);
    Rig::item(Rig::item(list, "Add a lane")->submenu, "Modulation (CC 1)")->action();
    r.ui.overlay->close();
    r.settle();
    REQUIRE(r.panel->lanes().lanes().size() == 2);
    CHECK(lane(r, 1).kind.id == 1);
    r.click(title(1));
    r.choose("Pitch bend");
    CHECK(lane(r, 1).kind.id == ControlPoint::pitchBend);
    r.click(title(1));
    r.choose("Velocity");                                    // both change places
    CHECK(lane(r, 0).kind.id == ControlPoint::pitchBend);
    CHECK(lane(r, 1).kind.id == LaneKind::velocity);

    const int high = lane(r, 0).getHeight();
    const RectF top = lane(r, 0).areaIn(r.root);
    r.drag({top.cx(), top.y - 3.0f}, {top.cx(), top.y - 23.0f});
    CHECK(lane(r, 0).getHeight() == high + 20);

    // Another piano roll finds the same lanes.
    r.panel = std::make_unique<PianoRoll>(r.ui);
    r.root.addAndMakeVisible(*r.panel);
    r.panel->setBounds(r.root.getLocalBounds());
    r.settle();
    REQUIRE(r.panel->lanes().lanes().size() == 2);
    CHECK(lane(r, 0).kind.id == ControlPoint::pitchBend);
    CHECK(lane(r, 0).getHeight() == high + 20);
    r.click(title(1));
    r.choose("Close this lane");
    CHECK(r.panel->lanes().lanes().size() == 1);
    r.click(title(0));
    r.choose("Close this lane");
    CHECK_FALSE(r.panel->lanes().isOpen());
    CHECK(r.text() == "60@0+240");
    r.panel->lanes().setOpen(true);
    r.settle();
    CHECK(lane(r, 0).getHeight() > 0);
}
