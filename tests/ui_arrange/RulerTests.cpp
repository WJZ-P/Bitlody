// The ruler: playhead, loop, markers and sections.
#include "Rig.h"

using namespace arrange_test;

namespace {

float numbers(Rig& r) { return r.placeOf("arrange.ruler").y + 29.0f; }
float loop(Rig& r) { return r.placeOf("arrange.ruler").y + 19.0f; }
float markers(Rig& r) { return r.placeOf("arrange.ruler").y + 7.0f; }

}  // namespace

TEST_CASE("a click on the numbers moves the playhead to the grid, Shift to the exact place") {
    Rig r;
    const float beat = r.x(kTicksPerBeat) - r.x(0);
    r.click(r.x(3 * kBar) + beat * 0.3f, numbers(r));
    CHECK(r.ui.engine().transport().tick == Approx(static_cast<double>(3 * kBar)));
    r.click(r.x(3 * kBar) + beat * 0.3f, numbers(r), kShift);
    CHECK(r.ui.engine().transport().tick == Approx(static_cast<double>(3 * kBar) + 0.3 * kTicksPerBeat).margin(40.0));
}

TEST_CASE("the loop is drawn, moved, resized and switched in its lane, and is no step for undo") {
    Rig r;
    const auto steps = r.steps();
    r.drag(r.x(2 * kBar), loop(r), r.x(6 * kBar), loop(r));
    CHECK(r.song().loop.enabled);
    CHECK(r.song().loop.start == 2 * kBar);
    CHECK(r.song().loop.end == 6 * kBar);
    r.drag(r.x(4 * kBar), loop(r), r.x(5 * kBar), loop(r));
    CHECK(r.song().loop.start == 3 * kBar);
    CHECK(r.song().loop.end == 7 * kBar);
    r.drag(r.x(7 * kBar) - 2.0f, loop(r), r.x(9 * kBar), loop(r));
    CHECK(r.song().loop.end == 9 * kBar);
    r.click(r.x(5 * kBar), loop(r));
    CHECK_FALSE(r.song().loop.enabled);
    r.click(r.x(5 * kBar), loop(r));
    CHECK(r.song().loop.enabled);
    CHECK(r.steps() == steps);
}

TEST_CASE("a double click makes a marker and asks for its name; it can be renamed, moved and deleted") {
    Rig r;
    r.doubleClick(r.x(4 * kBar) + 1.0f, markers(r));
    REQUIRE(r.song().markers.size() == 1);
    CHECK(r.song().markers[0].pos == 4 * kBar);
    r.input.type("Drop");
    r.input.key(juce::KeyPress(juce::KeyPress::returnKey));
    r.frames(5);
    CHECK(r.song().markers[0].name == "Drop");
    r.drag(r.x(4 * kBar) + 5.0f, markers(r), r.x(6 * kBar) + 5.0f, markers(r));
    CHECK(r.song().markers[0].pos == 6 * kBar);
    REQUIRE(r.shortcut("edit.delete"));
    CHECK(r.song().markers.empty());
    REQUIRE(r.doc().undo());
    CHECK(r.song().markers.size() == 1);
}

TEST_CASE("Ctrl and a drag make a section, whose ends can be moved; a click selects its time") {
    Rig r;
    r.drag(r.x(4 * kBar), markers(r), r.x(8 * kBar), markers(r), kMod);
    REQUIRE(r.song().markers.size() == 1);
    CHECK(r.song().markers[0].pos == 4 * kBar);
    CHECK(r.song().markers[0].length == 4 * kBar);
    r.input.key(juce::KeyPress(juce::KeyPress::returnKey));             // the name it suggests
    r.frames(5);
    r.drag(r.x(8 * kBar) - 2.0f, markers(r), r.x(10 * kBar), markers(r));
    CHECK(r.song().markers[0].length == 6 * kBar);
    r.click(r.x(6 * kBar), markers(r));
    CHECK(r.editor().rangeStart == 4 * kBar);
    CHECK(r.editor().rangeEnd == 10 * kBar);
}

TEST_CASE("another song while a marker is being dragged") {
    Rig r;
    r.doubleClick(r.x(4 * kBar) + 1.0f, markers(r));
    r.input.key(juce::KeyPress(juce::KeyPress::returnKey));
    r.frames(5);
    const float x = r.x(5 * kBar), y = markers(r);
    r.input.press(r.x(4 * kBar) + 5.0f, y);
    r.input.drag(x, y);
    r.doc().load(Project());
    r.frames(2);
    r.input.drag(x + 40.0f, y);
    r.input.release(x + 40.0f, y);
    CHECK(r.song().markers.empty());
    CHECK_FALSE(r.doc().inGroup());
}
