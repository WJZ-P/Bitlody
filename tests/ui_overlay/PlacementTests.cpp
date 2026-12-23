// Where floating boxes go. Pure geometry.
#include "ui/overlay/Placement.h"

#include <catch_amalgamated.hpp>

using namespace bitlody::ui;

namespace {
constexpr RectF kWindow{0, 0, 1000, 600};
bool inside(RectF r) { return r.x >= kWindowMargin && r.y >= kWindowMargin && r.right() <= kWindow.w - kWindowMargin && r.bottom() <= kWindow.h - kWindowMargin; }
}  // namespace

TEST_CASE("A menu drops below its control, or above it when there is more room", "[overlay][placement]") {
    const auto below = placeBelow({100, 50, 80, 24}, 200, 300, kWindow);
    CHECK(below.from == Edge::top);
    CHECK(below.box.x == 100.0f);
    CHECK(below.box.y == 77.0f);

    const auto above = placeBelow({100, 500, 80, 24}, 200, 300, kWindow);
    CHECK(above.from == Edge::bottom);
    CHECK(above.box.bottom() == 497.0f);

    // At the right edge it moves to the left instead of leaving the window.
    const auto right = placeBelow({950, 50, 40, 24}, 200, 300, kWindow);
    CHECK(inside(right.box));

    // Fits nowhere: the side with more room, and its beginning stays visible.
    const auto huge = placeBelow({100, 300, 80, 24}, 200, 900, kWindow);
    CHECK(huge.box.y == kWindowMargin);
}

TEST_CASE("A context menu has a corner at the pointer", "[overlay][placement]") {
    const auto normal = placeAtPointer(300, 200, 180, 240, kWindow);
    CHECK(normal.box.x == 300.0f);
    CHECK(normal.box.y == 200.0f);
    CHECK(normal.from == Edge::top);

    const auto corner = placeAtPointer(990, 590, 180, 240, kWindow);
    CHECK(corner.from == Edge::bottom);
    CHECK(inside(corner.box));
    CHECK(corner.box.right() <= 990.0f);
    CHECK(corner.box.bottom() <= 590.0f);

    // Taller than half the window in the middle of it: neither above nor below fits, so it covers the pointer.
    CHECK(inside(placeAtPointer(500, 300, 180, 580, kWindow).box));
}

TEST_CASE("A submenu lies beside its row, on the side where the menus are going", "[overlay][placement]") {
    const RectF row{300, 200, 160, 25};
    const auto right = placeBeside(row, 150, 120, kWindow, true, 2, 5);
    CHECK(right.from == Edge::left);
    CHECK(right.box.x == 458.0f);
    CHECK(right.box.y == 195.0f);           // the first rows line up

    const auto left = placeBeside(row, 150, 120, kWindow, false, 2, 5);
    CHECK(left.from == Edge::right);
    CHECK(left.box.right() == 302.0f);

    CHECK(placeBeside({800, 200, 160, 25}, 150, 120, kWindow, true, 2, 5).from == Edge::right);      // no room on the right
    CHECK(inside(placeBeside({300, 560, 160, 25}, 150, 400, kWindow, true, 2, 5).box));
}

TEST_CASE("Tooltips are centred and flip at the edge of the window", "[overlay][placement]") {
    const auto below = placeCentred({400, 100, 40, 24}, 120, 30, kWindow, false, 7);
    CHECK(below.box.cx() == Catch::Approx(420));
    CHECK(below.box.y == 131.0f);
    CHECK(placeCentred({400, 570, 40, 24}, 120, 30, kWindow, false, 7).from == Edge::bottom);
    CHECK(placeCentred({400, 2, 40, 24}, 120, 30, kWindow, true, 7).from == Edge::top);
    CHECK(inside(placeCentred({0, 100, 20, 20}, 200, 30, kWindow, false, 7).box));
}

TEST_CASE("The way to a submenu is a triangle", "[overlay][placement]") {
    const RectF submenu{300, 100, 150, 200};
    CHECK(headsFor(submenu, 200, 150, 220, 160));           // towards its middle
    CHECK(headsFor(submenu, 200, 150, 280, 270));           // towards its lower corner
    CHECK_FALSE(headsFor(submenu, 200, 150, 205, 190));     // nearly straight down
    CHECK_FALSE(headsFor(submenu, 200, 150, 190, 150));     // away from it
    CHECK_FALSE(headsFor(submenu, 200, 150, 200, 160));     // sideways only
    CHECK(headsFor({0, 100, 150, 200}, 250, 150, 220, 160));                // a submenu on the left
    CHECK_FALSE(headsFor({0, 100, 150, 200}, 250, 150, 260, 150));
}
