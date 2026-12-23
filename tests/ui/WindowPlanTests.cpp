// How the window is divided, for all sizes that people really have.
#include "ui/main/WindowPlan.h"

#include <catch_amalgamated.hpp>

using namespace bitlody::ui;

namespace {

int middleOf(int width, const WindowPlan& p) {
    const auto beside = [](int panel, bool floats) { return panel > 0 && !floats ? panel + metrics::gap : 0; };
    return width - 2 * metrics::gap - beside(p.browser, p.browserFloats) - beside(p.ai, p.aiFloats);
}

}  // namespace

TEST_CASE("the usual window gives every panel the size it wants") {
    const auto p = planWindow(1720, 968, {});
    CHECK(p.browser == metrics::browserWidth);
    CHECK(p.ai == metrics::aiPanelWidth);
    CHECK_FALSE(p.browserFloats);
    CHECK_FALSE(p.aiFloats);
    CHECK_FALSE(p.dockCovers);
    CHECK(middleOf(1720, p) == 1720 - 12 - 238 - 322);
    // About half and half, as in the drawing.
    CHECK(p.dock > 400);
    CHECK(p.dock < 460);
}

TEST_CASE("nothing gets too small or too large in any window") {
    for (int w = 480; w <= 5200; w += 37)
        for (int h = 300; h <= 3000; h += 61) {
            for (const bool browser : {true, false})
                for (const bool ai : {true, false}) {
                    PanelSizes wanted;
                    wanted.browser = 900;       // more than anybody gets
                    wanted.ai = 10;             // less
                    wanted.browserOpen = browser;
                    wanted.aiOpen = ai;
                    const auto p = planWindow(w, h, wanted);
                    INFO(w << " x " << h << " browser " << p.browser << " ai " << p.ai << " dock " << p.dock);
                    CHECK((p.browser == 0) == !browser);
                    CHECK((p.ai == 0) == !ai);
                    CHECK(p.browser <= w - 2 * metrics::gap);
                    CHECK(p.ai <= w - 2 * metrics::gap);
                    if (w >= 480) CHECK(middleOf(w, p) >= std::min(460, w - 2 * metrics::gap));
                    const int room = roomBetweenBars(h);
                    CHECK(p.dock <= room);
                    if (!p.dockCovers) CHECK(room - p.dock - metrics::gap >= 120);
                    else CHECK(p.dock == room);
                }
        }
}

TEST_CASE("a closed dock keeps its tabs, a full one takes everything") {
    PanelSizes wanted;
    wanted.dockOpen = false;
    CHECK(planWindow(1720, 968, wanted).dock == metrics::dockTabs);
    CHECK_FALSE(planWindow(1720, 968, wanted).dockCovers);
    wanted.dockOpen = wanted.dockFull = true;
    CHECK(planWindow(1720, 968, wanted).dock == roomBetweenBars(968));
    CHECK(planWindow(1720, 968, wanted).dockCovers);
}

TEST_CASE("in a small window the panels at the sides give way") {
    // 1366 x 768 at 200 percent: there is no room for three columns.
    const auto tiny = planWindow(683, 384, {});
    CHECK(tiny.aiFloats);
    CHECK_FALSE(tiny.browserFloats);
    CHECK(middleOf(683, tiny) >= 460);
    // The smallest window that is fine for everything
    const auto small = planWindow(metrics::minWidth, metrics::minHeight, {});
    CHECK_FALSE(small.aiFloats);
    CHECK(small.browser == metrics::browserWidth);
    CHECK_FALSE(small.dockCovers);
}
