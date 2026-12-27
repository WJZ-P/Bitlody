// What is on show: opening clips, scrolling and zooming, playing, keys, empty states, the tool bar, and what happens
// when the song changes under the hands of the user.
#include "Rig.h"

#include "core/Edit.h"
#include "ui/controls/Controls.h"
#include "ui/controls/Scroll.h"
#include "ui/pianoroll/RollToolbar.h"

using namespace bitlody;
using namespace bitlody::testing;

// --------------------------------------------------------------------------------- scroll and zoom
TEST_CASE("a clip is opened as a whole, a long one with eight bars, its notes in the middle") {
    Rig r;
    r.open({{0, kStep, 40}, {kStep, kStep, 44}}, 4, 2);
    CHECK(r.roll().rowHeight() == Catch::Approx(19.5f));
    CHECK(r.at(0, 40).y - r.at(0, 44).y == Catch::Approx(4.0 * 19.5));
    CHECK(r.roll().time.start() == Catch::Approx(static_cast<double>(2 * kBar)));
    CHECK(r.roll().time.end() == Catch::Approx(static_cast<double>(6 * kBar)));
    const RectF area = r.where("roll.notes");
    CHECK(r.at(0, 42).y == Catch::Approx(area.cy()).margin(16.0));
    r.open({{0, kStep, 60}}, 32);
    CHECK(r.roll().time.end() - r.roll().time.start() == Catch::Approx(static_cast<double>(8 * kBar)));
}

TEST_CASE("each clip is found again as it was left") {
    Rig r;
    const ClipId a = r.open({{0, kStep, 60}}, 16);
    const ClipId b = r.open({{0, kStep, 90}}, 4);
    r.show(a);
    r.roll().time.place(3000.0, 0.1, false);
    r.roll().rows.place(20.0, 11.0, false);
    const double top = r.roll().rows.targetStart();
    r.show(b);
    CHECK(r.roll().rows.targetStart() != top);
    CHECK(r.roll().rowHeight() == Catch::Approx(19.5f));
    r.show(a);
    CHECK(r.roll().time.targetStart() == Catch::Approx(3000.0));
    CHECK(r.roll().time.targetScale() == Catch::Approx(0.1));
    CHECK(r.roll().rows.targetStart() == Catch::Approx(top));
    CHECK(r.roll().rowHeight() == Catch::Approx(11.0f));
    r.roll().showAll(false);
    CHECK(r.roll().rowHeight() == Catch::Approx(19.5f));
}

TEST_CASE("the wheel scrolls, with Shift sideways, with Ctrl it zooms around the pointer") {
    Rig r;
    r.open({{0, kStep, 60}}, 16);
    const auto p = r.at(4 * kBar, 60);
    juce::MouseWheelDetails one{};
    one.deltaY = 120.0f / 256.0f;
    const float notch = wheelDistance(one.deltaY, one);      // as in all lists
    const double top = r.roll().rows.targetStart();
    r.wheel(p, 0.0f, -1.0f);
    CHECK((r.roll().rows.targetStart() - top) * r.roll().rows.scale() == Catch::Approx(static_cast<double>(notch)).margin(1.0));
    const double start = r.roll().time.targetStart();
    r.wheel(p, 0.0f, -1.0f, kShift);
    CHECK((r.roll().time.targetStart() - start) * r.roll().time.scale() == Catch::Approx(static_cast<double>(notch)).margin(1.0));
    const RectF area = r.where("roll.notes");
    const double under = r.roll().time.toContent(p.x - area.x), scale = r.roll().time.targetScale();
    r.wheel(p, 0.0f, 1.0f, kCtrl);
    CHECK(r.roll().time.targetScale() == Catch::Approx(scale * 1.15).epsilon(0.01));
    CHECK(r.roll().time.toContent(p.x - area.x) == Catch::Approx(under).margin(2.0));
    const double row = r.roll().rows.targetScale();
    r.wheel(p, 0.0f, 1.0f, kCtrl | kShift);
    CHECK(r.roll().rows.targetScale() > row);
    CHECK(r.text() == "60@0+240");                           // turning the wheel never changes a note
}

TEST_CASE("zooming has its limits, and the picture never runs away") {
    Rig r;
    r.open({{0, kStep, 60}}, 4, 1);
    const auto p = r.at(kBar, 60);
    for (int i = 0; i < 60; ++i) r.wheel(p, 0.0f, 4.0f, kCtrl);
    CHECK(r.roll().time.targetScale() <= 1.6 + 1.0e-9);
    for (int i = 0; i < 60; ++i) r.wheel(p, 0.0f, 4.0f, kCtrl | kShift);
    CHECK(r.roll().rowHeight() == Catch::Approx(24.0f));
    for (int i = 0; i < 80; ++i) r.wheel(p, 0.0f, -4.0f, kCtrl);
    CHECK(r.roll().time.start() >= 0.0);
    CHECK(r.roll().time.toView(static_cast<double>(kBar)) >= 0.0f);
    CHECK(r.roll().time.toView(static_cast<double>(5 * kBar)) <= r.where("roll.notes").w + 1.0f);
    for (int i = 0; i < 80; ++i) r.wheel(p, 0.0f, -4.0f, kCtrl | kShift);
    CHECK(r.roll().rowHeight() >= 1.9f);
    CHECK(r.roll().rows.start() >= -1.0e-6);
    CHECK(r.roll().rows.end() <= 128.0 + 1.0e-6);
    for (int i = 0; i < 40; ++i) r.wheel(p, 0.0f, -8.0f);
    CHECK(r.roll().rows.end() <= 128.0 + 1.0e-6);
}

TEST_CASE("Z goes to the selection and back") {
    Rig r;
    r.open({{0, kStep, 60}, {8 * kStep, 4 * kStep, 72}}, 16);
    r.panel->notes().takeFocus();
    const double start = r.roll().time.targetStart(), scale = r.roll().time.targetScale(), top = r.roll().rows.targetStart();
    r.select({1});
    CHECK(r.key("z"));
    CHECK(r.roll().time.targetScale() > 4.0 * scale);
    CHECK(r.roll().time.targetStart() <= 8.0 * kStep);
    CHECK(r.roll().time.targetEnd() >= 12.0 * kStep);
    CHECK(r.key("z"));
    CHECK(r.roll().time.targetScale() == Catch::Approx(scale));
    CHECK(r.roll().time.targetStart() == Catch::Approx(start).margin(0.01));
    CHECK(r.roll().rows.targetStart() == Catch::Approx(top).margin(0.01));
    CHECK(r.key("h"));
    CHECK(r.key("shift+f"));
    CHECK(r.roll().time.targetEnd() - r.roll().time.targetStart() == Catch::Approx(static_cast<double>(16 * kBar)).epsilon(0.02));
}

// ---------------------------------------------------------------------------------------- playing
TEST_CASE("the page turns at nine tenths, and not while the user looks elsewhere") {
    Rig r;
    r.open({{0, kStep, 60}}, 32);
    r.session->engine().playFrom(7 * kBar);
    r.play(1.0);                                             // half a bar at 120 BPM
    CHECK(r.roll().time.targetStart() > 5.0 * kBar);
    const double at = (r.session->engine().transport().tick - r.roll().time.targetStart()) * r.roll().time.scale() / r.roll().time.length();
    CHECK(at > 0.0);
    CHECK(at < 0.4);
    r.wheel(r.at(8 * kBar, 60), 0.0f, 20.0f, kShift);        // back to the start
    REQUIRE(r.roll().time.targetStart() < 1.0);
    r.play(0.3);
    CHECK(r.roll().time.targetStart() < 1.0);
    r.command("transport_stop");
    r.play(0.1);
    r.session->engine().play();
    r.play(0.1);
    CHECK(r.roll().time.targetStart() > 5.0 * kBar);         // started again it follows again
    r.editor().followPlayhead = false;
    r.editor().notify();
    r.roll().time.scrollTo(0.0, false);
    r.play(0.3);
    CHECK(r.roll().time.targetStart() < 1.0);
    r.session->engine().stop();
}

TEST_CASE("notes light up when they are heard, with the swing of the song") {
    Rig r;
    r.open({{0, kStep, 60}, {kStep, kStep, 62}, {2 * kStep, kStep, 64}});
    REQUIRE(r.doc().edit(EditInfo("Swing"), [](Project& p) -> Result<void> {
        p.swing = 1.0;
        return {};
    }).ok());
    r.settle();
    const auto notes = r.notes();
    std::vector<double> heard(3, -1.0);
    r.session->engine().playFrom(0);
    for (int i = 0; i < 60; ++i) {
        r.play(1.0 / 60.0);
        for (std::size_t n = 0; n < 3; ++n)
            if (heard[n] < 0.0 && r.roll().motion.look(notes[n].id, 0).hit > 0.0f) heard[n] = r.session->engine().transport().tick;
    }
    r.session->engine().stop();
    REQUIRE(heard[0] >= 0.0);
    REQUIRE(heard[1] >= 0.0);
    REQUIRE(heard[2] >= 0.0);
    CHECK(heard[0] < 60.0);
    CHECK(heard[1] > 270.0);                                 // the off-beat comes later than written
    CHECK(heard[1] < 400.0);
    CHECK(heard[2] >= 480.0);
    CHECK(heard[2] < 530.0);
}

TEST_CASE("the keyboard plays notes and selects them") {
    Rig r;
    r.open({{0, kStep, 60}, {4 * kStep, kStep, 60}, {8 * kStep, kStep, 62}});
    const RectF keys = r.where("roll.keys");
    const auto key = [&](int pitch, float across) { return gfx::Point{keys.x + keys.w * across, r.at(0, pitch).y}; };
    r.click(key(60, 0.8f), kCtrl);
    CHECK(r.selected() == "60@0+240 60@960+240");
    const auto steps = r.steps();
    r.press(key(60, 0.8f));
    r.move(key(62, 0.8f));
    r.release();
    CHECK(r.steps() == steps);
    CHECK(r.settle() < 60);
}

// ----------------------------------------------------------------------------------- what is there
TEST_CASE("without a clip the panel says so and makes one") {
    Rig r;
    CHECK(r.find("roll.create") != nullptr);
    CHECK_FALSE(r.panel->notes().isVisible());
    r.click("roll.create");
    REQUIRE(r.song().tracks.size() == 1);
    REQUIRE(r.song().tracks[0]->clips.size() == 1);
    CHECK(r.clip().length == 4 * kBar);
    CHECK(r.panel->notes().isVisible());
    CHECK(r.steps() == 1);                                   // track and clip together
    r.command("edit_undo");
    r.settle();
    CHECK(r.song().tracks.empty());
    CHECK(r.find("roll.create") != nullptr);
    CHECK(r.toasts.empty());
}

TEST_CASE("a new clip goes to the first free place on the selected track") {
    Rig r;
    const TrackId first = r.addTrack("One"), second = r.addTrack("Two");
    r.addClip(first, 0, 2, {});
    r.addClip(second, 0, 3, {});
    r.addClip(second, 4, 1, {});
    r.editor().track = second;
    r.editor().clip = {};
    r.editor().notify();
    r.settle();
    r.click("roll.create");
    CHECK(r.clip().start == 5 * kBar);
    CHECK(r.song().findTrack(second)->clips.size() == 3);
}

TEST_CASE("the clip on show may be deleted at any moment") {
    Rig r;
    r.open({{0, 4 * kStep, 60}, {4 * kStep, 4 * kStep, 64}});
    const auto remove = [&] {
        REQUIRE(r.doc().edit(EditInfo("Delete", Actor::ai("Claude")), [&](Project& p) -> Result<void> {
            p.tracks.erase(p.tracks.begin());
            return {};
        }).ok());
        r.settle();
    };
    SECTION("while nothing happens") { remove(); }
    SECTION("while a note is dragged") {
        r.press(r.at(2.0 * kStep, 60));
        r.move(r.at(6.0 * kStep, 62));
        remove();
        r.move({300.0f, 200.0f});
        r.release();
    }
    SECTION("while velocities are drawn") {
        const RectF lane = r.panel->lanes().lanes()[0]->areaIn(r.root);
        r.press({r.at(0, 60).x + 2.0f, lane.cy()});
        remove();
        r.move({300.0f, lane.cy()});
        r.release();
    }
    SECTION("while its menu is open") {
        r.click(r.at(14.0 * kStep, 60), kRight);
        REQUIRE_FALSE(r.menu().empty());
        const auto items = r.menu();
        remove();
        const std::function<void(const std::vector<MenuItem>&)> visit = [&](const std::vector<MenuItem>& list) {
            for (const auto& i : list) {
                if (i.action) i.action();
                visit(i.submenu);
            }
        };
        visit(items);
        r.ui.overlay->close();
        r.settle();
    }
    CHECK_FALSE(r.doc().inGroup());
    CHECK(r.find("roll.create") != nullptr);
    r.command("track_add", {{"name", "Still works"}});
}

TEST_CASE("another song may be opened in the middle of a drag") {
    Rig r;
    r.open({{0, 4 * kStep, 60}});
    r.press(r.at(2.0 * kStep, 60));
    r.move(r.at(6.0 * kStep, 62));
    r.doc().load(Project::createEmpty());
    r.settle();
    r.move({300.0f, 200.0f});
    r.release();
    CHECK_FALSE(r.doc().inGroup());
    CHECK(r.steps() == 0);
    r.open({{0, kStep, 60}});
    r.click(r.at(4.5 * kStep, 60));
    CHECK(r.notes().size() == 2);
}

TEST_CASE("the panel may go away in the middle of a drag, and puts the notes back") {
    Rig r;
    r.open({{0, 4 * kStep, 60}});
    const auto before = r.steps();
    r.press(r.at(2.0 * kStep, 60));
    r.move(r.at(6.0 * kStep, 62));
    r.panel.reset();
    CHECK(r.text() == "60@0+960");
    CHECK(r.steps() == before);
    CHECK_FALSE(r.doc().inGroup());
}

TEST_CASE("undo during a drag waits, and afterwards takes back the drag") {
    Rig r;
    r.open({{0, 4 * kStep, 60}});
    r.press(r.at(2.0 * kStep, 60));
    r.move(r.at(6.0 * kStep, 62));
    (void)r.session->run("edit_undo");
    r.move(r.at(8.0 * kStep, 62));
    r.release();
    CHECK(r.text() == "62@1440+960");
    r.command("edit_undo");
    CHECK(r.text() == "60@0+960");
}

// ------------------------------------------------------------------------------------------ tools
TEST_CASE("the tool bar keeps the important things when it gets narrow") {
    Rig r(1100, 420);
    r.open({{0, kStep, 60}});
    const auto shown = [&](const char* id) { return r.find(id) != nullptr; };
    CHECK(shown("roll.tools"));
    CHECK(shown("roll.follow"));
    CHECK(shown("roll.generate"));
    CHECK_FALSE(shown("roll.tool_menu"));
    for (const int width : {700, 520, 400, 330, 250, 200, 120}) {
        r.panel->setBounds(0, 0, width, 420);
        r.settle();
        INFO(width);
        CHECK(shown("roll.more"));
        CHECK((shown("roll.tools") || shown("roll.tool_menu")));
        const RectF bar = r.where("roll.toolbar");
        float right = 0.0f;
        for (const auto* child : r.find("roll.toolbar")->getChildren())
            if (child->isVisible()) {
                CHECK(static_cast<float>(child->getRight()) <= bar.w + 0.5f);
                right = std::max(right, static_cast<float>(child->getRight()));
            }
        CHECK(right > 0.0f);
    }
    r.panel->setBounds(0, 0, 330, 420);
    r.settle();
    r.click("roll.more");
    r.choose("Chord names above the notes");
    CHECK(r.toasts.empty());
}

TEST_CASE("the grid button: the magnet, the menu and the wheel") {
    Rig r(1100, 420);
    r.open({{0, kStep, 60}});
    const RectF grid = r.where("roll.grid");
    CHECK(r.editor().snap);
    r.click(gfx::Point{grid.x + 12.0f, grid.cy()});
    CHECK_FALSE(r.editor().snap);
    r.click(gfx::Point{grid.x + 12.0f, grid.cy()});
    CHECK(r.editor().snap);
    r.wheel({grid.cx(), grid.cy()}, 0.0f, 1.0f, kAlt);
    CHECK(r.editor().grid == 120);
    r.wheel({grid.cx(), grid.cy()}, 0.0f, -1.0f, kAlt);
    r.wheel({grid.cx(), grid.cy()}, 0.0f, -1.0f, kAlt);
    CHECK(r.editor().grid == 480);
    r.click(gfx::Point{grid.right() - 20.0f, grid.cy()});
    r.choose("Grid follows the zoom");
    CHECK(r.editor().grid == 0);
    CHECK(r.key("alt+5"));
    CHECK(r.editor().grid == 240);
}

TEST_CASE("the adaptive grid is as fine as it can be told apart, and does not flicker") {
    Rig r;
    r.open({{0, kStep, 60}}, 16);
    r.editor().grid = 0;
    r.editor().notify();
    for (const double perBeat : {256.0, 128.0, 64.0, 32.0, 16.0}) {
        r.roll().time.place(0.0, perBeat / 960.0, false);
        r.run(0.05);
        INFO(perBeat);
        CHECK(static_cast<double>(r.roll().grid.step()) * perBeat / 960.0 == Catch::Approx(16.0));
        r.roll().time.place(0.0, perBeat * 0.85 / 960.0, false);
        r.run(0.05);
        CHECK(static_cast<double>(r.roll().grid.step()) * perBeat / 960.0 == Catch::Approx(16.0));
    }
}

TEST_CASE("nothing is drawn while nothing moves") {
    Rig r;
    r.open({{0, kStep, 60}, {kStep, kStep, 64}});
    CHECK_FALSE(r.frame());
    r.hover(r.at(0.5 * kStep, 60));
    CHECK_FALSE(r.frame());
    r.hover(r.at(6.5 * kStep, 62));
    CHECK_FALSE(r.frame());
    r.click(r.at(6.5 * kStep, 62));
    CHECK_FALSE(r.frame());
    r.key("ctrl+z");
    CHECK_FALSE(r.frame());
    r.ai("notes_transpose", {{"clip", r.editor().clip.str()}, {"semitones", 1}});
    r.input.move(5.0f, 5.0f);
    CHECK(r.settle() < 150);                                 // the glow of the AI is over after a good second
    CHECK_FALSE(r.frame());
}

TEST_CASE("the view goes along when the clip is moved, and stays when it is only cut") {
    Rig r;
    const ClipId clip = r.open({{4 * kStep, kStep, 60}}, 4, 2);
    const float before = r.at(4 * kStep, 60).x;
    r.command("clip_move", {{"clip", clip.str()}, {"to", "9"}});
    r.settle();
    CHECK(r.clip().start == 8 * kBar);
    CHECK(r.at(4 * kStep, 60).x == Catch::Approx(before).margin(0.5));
    r.command("clip_resize", {{"clip", clip.str()}, {"start", "10"}});
    r.settle();
    CHECK(r.clip().start == 9 * kBar);
    CHECK(r.roll().time.targetStart() == Catch::Approx(static_cast<double>(8 * kBar)));
}

TEST_CASE("the ruler: locating, looping, the length of the clip") {
    Rig r;
    r.open({{0, kStep, 60}}, 2);
    const RectF ruler = r.where("roll.ruler");
    const auto numbers = [&](double tick) { return gfx::Point{r.at(tick, 60).x, ruler.y + 10.0f}; };
    const auto loop = [&](double tick) { return gfx::Point{r.at(tick, 60).x, ruler.y + 2.0f}; };
    const auto steps = r.steps();
    r.click(numbers(5.2 * kStep));
    CHECK(r.session->engine().transport().tick == Catch::Approx(5.0 * kStep));
    r.click(numbers(5.2 * kStep), 0, 2);
    CHECK(r.session->engine().transport().playing);
    r.session->engine().stop();

    r.command("loop_set", {{"start", "8"}, {"end", "9"}});       // out of the way
    r.settle();
    r.drag(loop(4.1 * kStep), loop(12.1 * kStep));
    CHECK(r.song().loop.enabled);
    CHECK(r.song().loop.start == 4 * kStep);
    CHECK(r.song().loop.end == 12 * kStep);
    r.drag(loop(8.0 * kStep), loop(10.0 * kStep));
    CHECK(r.song().loop.start == 6 * kStep);
    CHECK(r.song().loop.end == 14 * kStep);
    r.click(loop(8.0 * kStep));
    CHECK_FALSE(r.song().loop.enabled);
    r.press(loop(14.0 * kStep));
    r.move(loop(18.0 * kStep));
    CHECK(r.song().loop.end == 18 * kStep);
    r.panel->notes().takeFocus();
    CHECK(r.key("esc"));
    r.release();
    CHECK(r.song().loop.end == 14 * kStep);
    CHECK(r.steps() == steps);                               // none of this is part of the history

    const auto end = [&](double tick) { return gfx::Point{r.at(tick, 60).x - 2.0f, ruler.y + 14.0f}; };
    r.wheel(r.at(kBar, 60), 0.0f, -3.0f, kCtrl);
    r.drag(end(2 * kBar), end(3 * kBar));
    CHECK(r.clip().length == 3 * kBar);
    CHECK(r.steps() == steps + 1);
    r.press(end(3 * kBar));
    r.move(end(kBar));
    CHECK(r.clip().length < 2 * kBar);
    CHECK(r.key("esc"));
    r.release();
    CHECK(r.clip().length == 3 * kBar);
    CHECK(r.steps() == steps + 1);
    CHECK_FALSE(r.doc().inGroup());

    r.click(numbers(kBar), kRight);
    r.choose("Loop starts here");
    CHECK(r.song().loop.start == kBar);
    CHECK(r.song().loop.end > kBar);
    r.click(numbers(kBar), kRight);
    r.choose("Play from here");
    CHECK(r.session->engine().transport().playing);
    r.session->engine().stop();
}

TEST_CASE("the chords of all tracks stand above the notes, and a click selects the notes below") {
    Rig r;
    const TrackId pads = r.addTrack("Pads");
    r.addClip(pads, 0, 2, {{0, kBar, 57}, {0, kBar, 60}, {0, kBar, 64}, {kBar, kBar, 53}, {kBar, kBar, 57}, {kBar, kBar, 60}});
    r.open({{0, kStep, 72}, {kBar + kStep, kStep, 77}}, 2);
    r.run(0.5);
    const RectF ruler = r.where("roll.ruler");
    r.click(gfx::Point{r.at(kBar + 8 * kStep, 60).x, ruler.bottom() - 6.0f});
    CHECK(r.selected() == "77@4080+240");
    r.click(gfx::Point{r.at(8 * kStep, 60).x, ruler.bottom() - 6.0f});
    CHECK(r.selected() == "72@0+240");
}
