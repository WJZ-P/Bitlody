// The panels of the window: opening, closing, dragging, remembering.
#include "Rig.h"

#include "ui/overlay/AiCursor.h"

using namespace bitlody;
using namespace bitlody::ui;
using namespace bitlody::ui::test;
using Catch::Approx;

namespace {

RectF placed(const View& v, const View& root) { return v.areaIn(root).moved(v.slideX, v.slideY); }

// Panels as they lie beside each other: nothing overlaps and the gaps are all the same.
void checkTidy(Rig& rig) {
    const RectF browser = rig.area("browser.divider"), dock = rig.area("dock");
    const auto& w = *rig.window;
    CHECK(dock.bottom() == Approx(w.getHeight() - metrics::statusBar));
    CHECK(rig.find("dock")->slideX == 0.0f);
    CHECK(rig.find("dock")->slideY == 0.0f);
    CHECK(browser.w == metrics::gap);
}

}  // namespace

TEST_CASE("closing and opening the browser moves the middle without laying it out again and again") {
    Rig rig;
    const auto* arrangement = rig.window->activePanel();
    REQUIRE(arrangement != nullptr);
    const RectF before = placed(*arrangement, *rig.window);
    CHECK(before.x == Approx(metrics::gap * 2 + metrics::browserWidth));

    struct Counter final : juce::ComponentListener {
        int sizes = 0;
        void componentMovedOrResized(juce::Component&, bool, bool resized) override { sizes += resized ? 1 : 0; }
    } counter;
    const_cast<View*>(arrangement)->addComponentListener(&counter);

    REQUIRE(rig.key("f8"));
    CHECK_FALSE(rig.editor().browserOpen);
    // One frame later it is still close to where it was, although it is wider already.
    CHECK(placed(*arrangement, *rig.window).x == Approx(before.x).margin(40.0));
    float last = placed(*arrangement, *rig.window).x;
    for (int i = 0; i < 30; ++i) {
        rig.frames(1);
        const float x = placed(*arrangement, *rig.window).x;
        CHECK(x <= last + 0.6f);
        last = x;
    }
    CHECK(last == Approx(metrics::gap));
    CHECK(counter.sizes <= 1);

    REQUIRE(rig.key("f8"));
    rig.frames();
    CHECK(rig.editor().browserOpen);
    CHECK(placed(*arrangement, *rig.window).x == Approx(before.x));
    CHECK(placed(*arrangement, *rig.window).w == Approx(before.w));
    CHECK(counter.sizes <= 2);
    const_cast<View*>(arrangement)->removeComponentListener(&counter);
    checkTidy(rig);
}

TEST_CASE("toggling faster than the animation ends in the right place") {
    Rig rig;
    for (int i = 0; i < 7; ++i) {
        rig.key("f8");
        rig.key("f4");
        rig.frames(2);
        rig.key("ctrl+alt+e");
        rig.frames(1);
    }
    rig.frames();
    CHECK_FALSE(rig.editor().browserOpen);
    CHECK_FALSE(rig.editor().aiPanelOpen);
    CHECK(rig.editor().dock == DockTab::none);
    CHECK(rig.area("dock").h == Approx(metrics::dockTabs));
    CHECK(rig.area("dock").x == Approx(metrics::gap));
    CHECK(rig.area("dock").w == Approx(1720 - 2 * metrics::gap));
    checkTidy(rig);
}

TEST_CASE("handles change the sizes, close a panel that gets too small, and remember") {
    Rig rig;
    const RectF handle = rig.area("browser.divider");
    rig.input->press(handle.cx(), 400);
    rig.input->drag(handle.cx() + 80, 400);
    rig.frames(1);
    CHECK(rig.window->sizes().browser == Approx(metrics::browserWidth + 80));
    // The panel is as wide as the pointer says in the same frame: no spring in the hand.
    CHECK(rig.area("browser.divider").cx() == Approx(handle.cx() + 80));
    rig.input->drag(60, 400);
    rig.frames(1);
    CHECK_FALSE(rig.editor().browserOpen);
    rig.input->drag(handle.cx() + 40, 400);
    rig.frames();
    CHECK(rig.editor().browserOpen);
    rig.input->release(handle.cx() + 40, 400);
    rig.frames();
    CHECK(rig.window->sizes().browser == Approx(metrics::browserWidth + 40));
    CHECK(rig.session->settings().get<Json>("ui.layout", {})["browser"]["width"] == Approx(metrics::browserWidth + 40));

    rig.click("browser.divider", 2);
    rig.frames();
    CHECK(rig.window->sizes().browser == Approx(metrics::browserWidth));

    // The handle of a closed panel waits at the edge of the window.
    rig.key("f8");
    rig.frames();
    rig.input->press(3, 400);
    rig.input->drag(260, 400);
    rig.input->release(260, 400);
    rig.frames();
    CHECK(rig.editor().browserOpen);

    const RectF line = rig.area("dock.divider");
    rig.input->press(line.cx(), line.cy());
    rig.input->drag(line.cx(), line.cy() - 100);
    rig.input->release(line.cx(), line.cy() - 100);
    rig.frames();
    CHECK(rig.area("dock.divider").cy() == Approx(line.cy() - 100));
    rig.click("dock.divider", 2);
    rig.frames();
    CHECK(rig.area("dock.divider").cy() == Approx(line.cy()));
}

TEST_CASE("the dock changes panels, fills the height and closes to its tabs") {
    Rig rig;
    CHECK(rig.window->dock().shown() == DockTab::pianoRoll);
    CHECK(rig.window->dock().panel(DockTab::mixer) == nullptr);     // nobody has asked for it yet
    rig.key("f9");
    CHECK(rig.editor().dock == DockTab::mixer);
    REQUIRE(rig.window->dock().panel() != nullptr);
    CHECK(rig.window->dock().panel()->isVisible());                 // at once, whatever the picture does
    CHECK(rig.window->activePanel() == rig.window->dock().panel());
    CHECK_FALSE(rig.window->dock().panel(DockTab::pianoRoll)->isVisible());

    // The same key again closes it.
    rig.key("f9");
    rig.frames();
    CHECK(rig.editor().dock == DockTab::none);
    CHECK(rig.window->dock().panel() == nullptr);
    CHECK(rig.area("dock").h == Approx(metrics::dockTabs));

    // A click on the tab that was used last opens it.
    const RectF tabs = rig.area("dock.tabs");
    rig.input->click(tabs.x + 20, tabs.cy());
    rig.frames();
    CHECK(rig.editor().dock == DockTab::pianoRoll);
    rig.click("dock.open");
    rig.frames();
    CHECK(rig.editor().dock == DockTab::none);
    rig.click("dock.open");
    rig.frames();
    CHECK(rig.editor().dock == DockTab::pianoRoll);

    // Double click on the empty part of the bar
    const RectF dock = rig.area("dock");
    const RectF full = rig.area("dock.full");
    rig.input->click(full.x - 40, dock.y + 6, {}, 2);
    rig.frames();
    CHECK(rig.area("dock").y == Approx(metrics::topBar + metrics::gap));
    rig.key("f5");                                                  // the arrangement
    rig.frames();
    CHECK(rig.area("dock").y == Approx(dock.y));
    CHECK(rig.window->activePanel() != rig.window->dock().panel());
}

TEST_CASE("the layout is the same after a restart") {
    const juce::ScopedJuceInitialiser_GUI init;
    const juce::File folder = juce::File::createTempFile("layout");
    folder.createDirectory();
    {
        Rig rig(1720, 968, folder, [](Session& s) { s.settings().set("welcomed", true); });
        rig.key("f4");
        rig.key("f9");
        const RectF handle = rig.area("browser.divider");
        rig.input->press(handle.cx(), 400);
        rig.input->drag(handle.cx() + 50, 400);
        rig.input->release(handle.cx() + 50, 400);
        rig.frames();
    }
    {
        Rig rig(1366, 768, folder);
        CHECK_FALSE(rig.editor().aiPanelOpen);
        CHECK(rig.editor().browserOpen);
        CHECK(rig.editor().dock == DockTab::mixer);
        CHECK(rig.window->dock().shown() == DockTab::mixer);
        CHECK(rig.window->sizes().browser == Approx(metrics::browserWidth + 50));
    }
    // Whatever is in the file, the program starts.
    {
        Rig rig(1366, 768, folder, [](Session& s) { s.settings().set("ui.layout", {{"browser", 7}, {"ai", {{"width", "wide"}}}, {"dock", {{"tab", 3}, {"height", -50000}}}}); });
        CHECK(rig.window->dock().shown() == DockTab::pianoRoll);
        CHECK(rig.area("dock").h >= 160);
    }
    folder.deleteRecursively();
}

TEST_CASE("an AI may show a panel, but the keyboard stays with the user") {
    Rig rig;
    const View* mine = rig.window->activePanel();
    bool done = false;
    rig.session->runAs(Actor::ai("Claude Code"), {}, "ui_show", {{"panel", "mixer"}}, [&](CommandResult r) { done = r.ok(); });
    rig.frames();
    REQUIRE(done);
    CHECK(rig.window->dock().shown() == DockTab::mixer);
    CHECK(rig.window->activePanel() == mine);
    // The same from the user goes to the panel that was asked for.
    REQUIRE(rig.session->run("ui_show", {{"panel", "step_grid"}}));
    rig.frames(2);
    CHECK(rig.window->activePanel() == rig.window->dock().panel());
}

TEST_CASE("small windows and large zooms keep every panel usable") {
    for (const auto& [w, h] : {std::pair{1100, 640}, {1366, 768}, {683, 384}, {960, 540}, {2560, 1440}, {3840, 2160}}) {
        Rig rig(w, h);
        INFO(w << " x " << h);
        rig.addTrack();
        for (const char* key : {"f8", "f4", "f9", "ctrl+alt+e", "f8", "f4", "ctrl+alt+e"}) {
            rig.key(key);
            rig.frames();
            CHECK(rig.area("dock").w >= std::min(460.0f, static_cast<float>(w - 2 * metrics::gap)));
            CHECK(rig.area("dock").bottom() == Approx(h - metrics::statusBar));
            const RectF tabs = rig.area("dock.tabs"), open = rig.area("dock.open");
            CHECK(tabs.right() <= open.x);
        }
        rig.window->setBounds(0, 0, 1720, 968);
        rig.frames(2);
        checkTidy(rig);
    }
}

TEST_CASE("a panel that floats over the middle is not crossed by what lies below it") {
    Rig rig(683, 384);
    const RectF ai = rig.area("ai_panel"), divider = rig.area("dock.divider");
    CHECK(divider.right() <= ai.x);
    CHECK(divider.w > 100.0f);
    // A click where the dock begins below it reaches the panel, not the handle.
    const float height = rig.area("dock").h;
    rig.input->press(ai.cx(), divider.cy());
    rig.input->drag(ai.cx(), divider.cy() - 60.0f);
    rig.input->release(ai.cx(), divider.cy() - 60.0f);
    rig.frames();
    CHECK(rig.area("dock").h == Approx(height));
}
