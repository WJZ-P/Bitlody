// Automation lanes: points, curves, the pencil, the lane header and the keyboard.
#include "Rig.h"
#include "core/Automation.h"
#include "devices/Param.h"

using namespace arrange_test;

namespace {

double normalOf(double db) { return mixerParam("volume")->toNormal(db); }

// The height of a volume curve, 0..1
double heightAt(std::vector<AutomationPoint> points, Tick at) {
    for (auto& p : points) p.value = normalOf(p.value);
    return automationAt(points, static_cast<double>(at), -1.0);
}

}  // namespace

TEST_CASE("A shows the automation of the selected track, and makes a lane when there is none") {
    Rig r;
    r.click(70, r.name(r.lead));
    REQUIRE(r.shortcut("track.automation"));
    REQUIRE(r.track(r.lead).automation.size() == 1);
    CHECK(r.track(r.lead).automation[0]->visible);
    CHECK(r.track(r.lead).automation[0]->target == ParamRef{{}, "volume"});
    r.frames(40);
    const auto steps = r.steps();
    REQUIRE(r.shortcut("track.automation"));
    CHECK_FALSE(r.track(r.lead).automation[0]->visible);
    CHECK(r.steps() == steps);                          // showing and hiding is no step for undo
    r.frames(40);
    CHECK(r.input.findById("arrange." + r.track(r.lead).automation[0]->id.str()) == nullptr);
}

TEST_CASE("a click on the curve adds a point that can be dragged on at once") {
    Rig r;
    const LaneId lane = r.volumeLane(r.lead, {{0, 0.0}, {8 * kBar, 0.0}});
    const auto points = [&]() -> const std::vector<AutomationPoint>& { return r.song().findLane(lane)->points; };
    const float y = r.height(lane, normalOf(0.0));
    const auto steps = r.steps();
    r.drag(r.x(4 * kBar), y, r.x(4 * kBar), r.height(lane, 0.3));
    REQUIRE(points().size() == 3);
    CHECK(points()[1].pos == 4 * kBar);
    CHECK(normalOf(points()[1].value) == Approx(0.3).margin(0.05));
    CHECK(r.steps() == steps + 1);
    // Dragging it: sideways it snaps, and it can go past others, which are replaced.
    r.drag(r.x(4 * kBar), r.height(lane, normalOf(points()[1].value)), r.x(5 * kBar) + 3.0f, r.height(lane, 0.6));
    CHECK(points()[1].pos == 5 * kBar);
    CHECK(normalOf(points()[1].value) == Approx(0.6).margin(0.05));
    // A double click removes it, and one on an empty place adds one there.
    r.doubleClick(r.x(5 * kBar), r.height(lane, normalOf(points()[1].value)));
    CHECK(points().size() == 2);
    r.doubleClick(r.x(2 * kBar), r.height(lane, 0.2));
    REQUIRE(points().size() == 3);
    CHECK(points()[1].pos == 2 * kBar);
    CHECK(normalOf(points()[1].value) == Approx(0.2).margin(0.05));
}

TEST_CASE("Alt bends a segment, a double click on its handle makes it straight") {
    Rig r;
    const LaneId lane = r.volumeLane(r.lead, {{0, -30.0}, {8 * kBar, 0.0}});
    const double middle = (normalOf(-30.0) + normalOf(0.0)) / 2.0;
    r.drag(r.x(4 * kBar), r.height(lane, middle), r.x(4 * kBar), r.height(lane, middle) - 20.0f, kAlt);
    const double curve = r.song().findLane(lane)->points[0].curve;
    CHECK(curve != 0.0);
    const double at = normalOf(-30.0) + (normalOf(0.0) - normalOf(-30.0)) * bendCurve(0.5, curve);
    r.doubleClick(r.x(4 * kBar), r.height(lane, at));
    CHECK(r.song().findLane(lane)->points[0].curve == 0.0);
}

TEST_CASE("a frame selects points; keys move, copy and delete them") {
    Rig r;
    const LaneId lane = r.volumeLane(r.lead, {{kBar, -6.0}, {2 * kBar, -6.0}, {3 * kBar, -6.0}, {8 * kBar, -6.0}});
    const auto points = [&]() -> const std::vector<AutomationPoint>& { return r.song().findLane(lane)->points; };
    r.drag(r.x(kBar / 2), r.height(lane, 0.95), r.x(3 * kBar + kBar / 2), r.height(lane, 0.05));
    const auto steps = r.steps();
    REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::upKey)));
    REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::upKey)));
    CHECK(normalOf(points()[0].value) == Approx(normalOf(-6.0) + 0.02).margin(0.001));
    CHECK(normalOf(points()[2].value) == Approx(normalOf(-6.0) + 0.02).margin(0.001));
    CHECK(points()[3].value == Approx(-6.0));
    CHECK(r.steps() == steps + 1);
    REQUIRE(r.shortcut("edit.copy"));
    r.ui.engine().setPosition(10 * kBar);
    r.frames(3);
    REQUIRE(r.shortcut("edit.paste"));
    REQUIRE(points().size() == 8);                      // one more keeps the old curve up to there
    CHECK(points()[4].pos == 10 * kBar);
    CHECK(points()[7].pos == 12 * kBar);
    REQUIRE(r.shortcut("edit.delete"));                 // the pasted ones are selected now
    CHECK(points().size() == 4);
}

TEST_CASE("Alt copies points instead of moving them") {
    Rig r;
    const LaneId lane = r.volumeLane(r.lead, {{kBar, -6.0}, {2 * kBar, -12.0}, {6 * kBar, 0.0}});
    const auto points = [&]() -> const std::vector<AutomationPoint>& { return r.song().findLane(lane)->points; };
    r.drag(r.x(kBar / 2), r.height(lane, 0.95), r.x(3 * kBar), r.height(lane, 0.05));       // the first two
    const float y = r.height(lane, normalOf(-6.0));
    const auto steps = r.steps();
    r.drag(r.x(kBar), y, r.x(4 * kBar), y, kAlt);
    REQUIRE(points().size() == 5);
    CHECK(r.steps() == steps + 1);
    CHECK(points()[0].pos == kBar);
    CHECK(points()[1].pos == 2 * kBar);
    CHECK(points()[2].pos == 4 * kBar);
    CHECK(points()[3].pos == 5 * kBar);
    CHECK(points()[2].value == Approx(-6.0).margin(0.2));
    CHECK(points()[3].value == Approx(-12.0).margin(0.2));
    // The copies are the selected ones.
    REQUIRE(r.shortcut("edit.delete"));
    REQUIRE(points().size() == 3);
    CHECK(points()[2].pos == 6 * kBar);
}

TEST_CASE("the pencil draws steps on the grid, or a line by hand with Shift") {
    Rig r;
    const LaneId lane = r.volumeLane(r.lead, {{0, 0.0}});
    REQUIRE(r.shortcut("tool.draw"));
    const auto steps = r.steps();
    r.drag(r.x(kBar) + 1.0f, r.height(lane, 0.5), r.x(2 * kBar) - 1.0f, r.height(lane, 0.5), {}, 16);
    const auto& points = r.song().findLane(lane)->points;
    REQUIRE(points.size() >= 3);
    CHECK(r.steps() == steps + 1);
    CHECK(heightAt(points, kBar + kBar / 2) == Approx(0.5).margin(0.05));
    CHECK(heightAt(points, kBar / 2) == Approx(normalOf(0.0)).margin(0.02));
}

TEST_CASE("the lane header: switch it off, hide it, resize it") {
    Rig r;
    const LaneId lane = r.volumeLane(r.lead, {{0, 0.0}, {kBar, -6.0}});
    const std::string id = "arrange." + lane.str();
    const RectF on = r.placeOf(id + ".on");
    r.click(on.cx(), on.cy());
    CHECK_FALSE(r.song().findLane(lane)->enabled);
    RectF h = r.placeOf(id);
    r.drag(100, h.bottom() - 1.0f, 100, h.bottom() + 29.0f);
    CHECK(r.placeOf(id).h == Approx(h.h + 30.0f));
    const RectF hide = r.placeOf(id + ".hide");
    r.click(hide.cx(), hide.cy());
    r.frames(40);
    CHECK_FALSE(r.song().findLane(lane)->visible);
    CHECK(r.song().findLane(lane)->points.size() == 2);
}

TEST_CASE("the name of a lane opens a searchable list of parameters") {
    Rig r;
    const LaneId lane = r.volumeLane(r.lead, {{0, 0.0}, {kBar, -6.0}});
    const RectF name = r.placeOf("arrange." + lane.str() + ".param");
    r.click(name.x + 20.0f, name.cy());
    REQUIRE(r.input.findById("param_picker") != nullptr);
    r.input.type("pan");
    r.frames(3);
    r.input.key(juce::KeyPress(juce::KeyPress::returnKey));
    r.frames(40);
    CHECK(r.input.findById("param_picker") == nullptr);
    REQUIRE(r.track(r.lead).automation.size() == 2);
    const auto& lanes = r.track(r.lead).automation;
    const auto pan = std::find_if(lanes.begin(), lanes.end(), [](const auto& l) { return l->target.param == "pan"; });
    REQUIRE(pan != lanes.end());
    CHECK((*pan)->visible);
    CHECK_FALSE(r.song().findLane(lane)->visible);      // the row shows the other one now
}
