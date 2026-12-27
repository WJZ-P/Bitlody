// Moving, resizing, erasing, cutting, muting and selecting notes with the mouse.
#include "Rig.h"
#include "ui/pianoroll/NotePainter.h"

using namespace bitlody;
using namespace bitlody::testing;

// ------------------------------------------------------------------------------------------- move
TEST_CASE("a note is dragged in steps of the grid and keeps its offset") {
    Rig r;
    r.open({{4 * kStep + 13, 4 * kStep, 60}});
    const auto before = r.steps();
    r.drag(r.at(6.0 * kStep, 60), r.at(9.0 * kStep + 40, 63));
    CHECK(r.text() == "63@1693+960");                        // three steps, and 13 ticks late as before
    CHECK(r.steps() == before + 1);
    CHECK(r.selected() == "63@1693+960");
    r.drag(r.at(9.0 * kStep, 63), r.at(9.0 * kStep + 70, 63), kShift);
    CHECK(r.notes()[0].start > 1693 + 40);                   // Shift: without the grid
    CHECK(r.notes()[0].start < 1693 + 100);
}

TEST_CASE("a drag that comes back leaves no undo step") {
    Rig r;
    r.open({{4 * kStep, 4 * kStep, 60}});
    const auto before = r.steps();
    r.press(r.at(6.0 * kStep, 60));
    r.move(r.at(12.0 * kStep, 64));
    r.move(r.at(6.0 * kStep, 60));
    r.release();
    CHECK(r.text() == "60@960+960");
    CHECK(r.steps() == before);
}

TEST_CASE("Ctrl locks the axis with the shorter way") {
    Rig r;
    r.open({{4 * kStep, 4 * kStep, 60}});
    r.press(r.at(6.0 * kStep, 60));
    r.move(r.at(14.0 * kStep, 62), kCtrl);
    CHECK(r.text() == "60@2880+960");
    r.move(r.at(6.6 * kStep, 66), kCtrl);
    CHECK(r.text() == "66@960+960");
    r.move(r.at(14.0 * kStep, 62));                          // let go again
    CHECK(r.text() == "62@2880+960");
    r.release();
}

TEST_CASE("Alt copies, and it can be pressed and released while dragging") {
    Rig r;
    r.open({{0, 4 * kStep, 60}, {4 * kStep, 4 * kStep, 64}});
    r.select({0, 1});
    const auto before = r.steps();
    r.press(r.at(2.0 * kStep, 60));
    r.move(r.at(10.0 * kStep, 60));
    CHECK(r.text() == "60@1920+960 64@2880+960");
    r.move(r.at(10.0 * kStep, 60), kAlt);
    CHECK(r.text() == "60@0+960 64@960+960 60@1920+960 64@2880+960");
    r.move(r.at(10.0 * kStep, 60));
    CHECK(r.text() == "60@1920+960 64@2880+960");
    r.move(r.at(10.0 * kStep, 60), kAlt);
    juce::Thread::sleep(90);                                 // keys that change right before the release do not count
    r.release(kAlt);
    CHECK(r.text() == "60@0+960 64@960+960 60@1920+960 64@2880+960");
    CHECK(r.selected() == "60@1920+960 64@2880+960");        // the copies
    CHECK(r.steps() == before + 1);
}

TEST_CASE("a grabbed note that is not selected moves alone, a selected one takes the others along") {
    Rig r;
    r.open({{0, 4 * kStep, 60}, {8 * kStep, 4 * kStep, 62}, {16 * kStep, 4 * kStep, 64}});
    r.select({0, 1});
    r.drag(r.at(18.0 * kStep, 64), r.at(22.0 * kStep, 64));
    CHECK(r.text() == "60@0+960 62@1920+960 64@4800+960");
    CHECK(r.selected() == "64@4800+960");
    r.select({0, 1});
    r.drag(r.at(10.0 * kStep, 62), r.at(12.0 * kStep, 61));
    CHECK(r.text() == "59@480+960 61@2400+960 64@4800+960");
}

TEST_CASE("notes stop together at the start of the clip and at the ends of the keyboard") {
    Rig r;
    r.open({{2 * kStep, 4 * kStep, 60}, {8 * kStep, 4 * kStep, 62}});
    r.select({0, 1});
    r.drag(r.at(10.0 * kStep, 62), r.at(1.0 * kStep, 62));
    CHECK(r.text() == "60@0+960 62@1440+960");
    r.roll().select({});
    r.command("notes_transpose", {{"clip", r.editor().clip.str()}, {"semitones", 60}});
    r.select({0, 1});
    r.roll().revealNotes(r.editor().notes, false);
    r.settle();
    r.drag(r.at(8.0 * kStep, 122), r.at(8.0 * kStep, 127));
    r.drag(r.at(8.0 * kStep, r.notes()[1].pitch), r.at(8.0 * kStep, 127));
    CHECK(r.notes()[1].pitch - r.notes()[0].pitch == 2);     // the interval between them survives
    CHECK(r.notes()[1].pitch == 127);
}

TEST_CASE("with scale snap notes move by steps of the scale") {
    Rig r;
    r.command("key_set", {{"key", "C major"}});
    r.open({{0, 4 * kStep, 60}, {4 * kStep, 4 * kStep, 64}});
    r.editor().scaleSnap = true;
    r.select({0, 1});
    r.drag(r.at(2.0 * kStep, 60), r.at(2.0 * kStep, 62));
    CHECK(r.text() == "62@0+960 65@960+960");                // C -> D, E -> F: not E -> F sharp
}

TEST_CASE("clicks on notes select them and make them the model for new ones") {
    Rig r;
    r.open({{0, 4 * kStep, 60, 77}, {8 * kStep, 2 * kStep, 62, 101}});
    r.click(r.at(2.0 * kStep, 60));
    CHECK(r.selected() == "60@0+960");
    CHECK(r.editor().lastLength == 960);
    CHECK(r.editor().lastVelocity == 77);
    r.click(r.at(9.0 * kStep, 62), kCtrl);
    CHECK(r.selected() == "60@0+960 62@1920+480");
    r.click(r.at(2.0 * kStep, 60), kShift);
    CHECK(r.selected() == "62@1920+480");
    r.click(r.at(2.0 * kStep, 60), kCtrl);
    // One of several: the press leaves them all, so that they can be dragged; the click picks this one.
    r.press(r.at(2.0 * kStep, 60));
    CHECK(r.selected() == "60@0+960 62@1920+480");
    r.release();
    CHECK(r.selected() == "60@0+960");
    CHECK(r.steps() == 2);                                   // the track and the clip: selecting is no edit
}

// ----------------------------------------------------------------------------------------- resize
TEST_CASE("the edges of a note change its length") {
    Rig r;
    r.open({{4 * kStep, 4 * kStep, 60}});
    const float edge = r.at(8.0 * kStep, 60).x;
    r.drag({edge - 2.0f, r.at(0, 60).y}, {r.at(12.0 * kStep, 60).x - 2.0f, r.at(0, 60).y});
    CHECK(r.text() == "60@960+1920");
    CHECK(r.editor().lastLength == 1920);
    const float left = r.at(4.0 * kStep, 60).x;
    r.drag({left + 2.0f, r.at(0, 60).y}, {r.at(6.0 * kStep, 60).x, r.at(0, 60).y});
    CHECK(r.text() == "60@1440+1440");                       // the end stays
    r.drag({r.at(12.0 * kStep, 60).x + 2.0f, r.at(0, 60).y}, {r.at(1.0 * kStep, 60).x, r.at(0, 60).y});      // from just outside, and too far
    CHECK(r.text() == "60@1440+240");
}

TEST_CASE("several notes grow by the same amount, or as a whole with Alt") {
    Rig r;
    r.open({{0, 2 * kStep, 60}, {4 * kStep, 4 * kStep, 62}});
    r.select({0, 1});
    const float edge = r.at(8.0 * kStep, 62).x - 2.0f, y = r.at(0, 62).y;
    SECTION("plain") {
        r.drag({edge, y}, {edge + r.at(2.0 * kStep, 0).x - r.at(0, 0).x, y});
        CHECK(r.text() == "60@0+960 62@960+1440");
    }
    SECTION("stretched") {
        r.drag({edge, y}, {edge + r.at(8.0 * kStep, 0).x - r.at(0, 0).x, y}, kAlt);
        CHECK(r.text() == "60@0+960 62@1920+1920");
    }
}

// ------------------------------------------------------------------------------------------ erase
TEST_CASE("erasing edits immediately and leaves falling fragments behind") {
    Rig r;
    r.open({{4 * kStep, 4 * kStep, 60}});
    const auto note = r.notes().front();
    const auto point = r.at(5 * kStep, 60);
    r.input.click(point.x, point.y, juce::ModifierKeys(kRight));
    REQUIRE(r.notes().empty());
    auto& motion = r.roll().motion;
    REQUIRE(motion.dying().size() == 1);
    SECTION("a quick undo cancels the outgoing image") {
        REQUIRE(r.doc().undo());
        REQUIRE(r.notes().size() == 1);
        CHECK(motion.dying().empty());
        CHECK(motion.look(note.id, 0).born == 1.0f);
    }
    SECTION("reduced motion never leaves a ghost") {
        motion.step(0.001, true);
        CHECK(motion.dying().empty());
    }
    SECTION("the pieces follow stable paths and fall below the key without pixel dissolve") {
        roll::NotePainter painter(r.roll());
        const auto area = r.where("roll.notes");
        const auto original = painter.areaOf(note.start, note.length, note.pitch);
        gfx::DrawList frame;
        const auto render = [&]() {
            frame.reset(900, 460, 1.0f, {});
            gfx::Canvas canvas(frame, resources());
            painter.notes(canvas, {0, 0, area.w, area.h});
            return frame.quads;
        };
        motion.step(0.08, false);
        const auto early = render();
        REQUIRE(early.size() >= 3);
        const auto sameTime = render();
        REQUIRE(sameTime.size() == early.size());
        for (std::size_t i = 0; i < early.size(); ++i) {
            CHECK(early[i].dissolve == 0.0f);
            CHECK(early[i].x == sameTime[i].x);
            CHECK(early[i].y == sameTime[i].y);
        }
        motion.step(0.2, false);
        const auto late = render();
        REQUIRE_FALSE(late.empty());
        CHECK(std::any_of(late.begin(), late.end(), [&](const gfx::Quad& q) { return q.y > original.bottom() + 8.0f; }));
        CHECK(std::any_of(late.begin(), late.end(), [](const gfx::Quad& q) { return gfx::Color::unpack(q.c0).a < 200; }));
        motion.step(0.15, false);
        CHECK(motion.dying().empty());
        CHECK(render().empty());
    }
    SECTION("a whole selection has a bounded draw cost") {
        for (int i = 0; i < 500; ++i) {
            auto other = note;
            other.id = NoteId{static_cast<std::uint32_t>(5000 + i)};
            motion.die(other);
        }
        motion.step(0.1, false);
        gfx::DrawList frame;
        frame.reset(900, 460, 1.0f, {});
        gfx::Canvas canvas(frame, resources());
        roll::NotePainter(r.roll()).notes(canvas, {0, 0, 900, 460});
        CHECK_FALSE(frame.quads.empty());
        CHECK(frame.quads.size() <= 720);
    }
}

TEST_CASE("the right mouse button deletes, and keeps deleting while it is dragged") {
    Rig r;
    r.open({{0, kStep, 60}, {kStep, kStep, 60}, {2 * kStep, kStep, 60}, {3 * kStep, kStep, 60}, {3 * kStep, kStep, 62}});
    r.click(r.at(0.5 * kStep, 60), kRight);
    CHECK(r.text() == "60@240+240 60@480+240 60@720+240 62@720+240");
    const auto before = r.steps();
    r.drag(r.at(1.5 * kStep, 60), r.at(3.5 * kStep, 60), kRight);
    CHECK(r.text() == "62@720+240");
    CHECK(r.steps() == before + 1);
    r.command("edit_undo");
    CHECK(r.notes().size() == 4);
    CHECK(r.menu().empty());
}

TEST_CASE("the right mouse button on nothing opens the menu") {
    Rig r;
    r.open({{0, kStep, 60}});
    r.click(r.at(8.0 * kStep, 60), kRight);
    CHECK_FALSE(r.menu().empty());
    r.ui.overlay->close();
    r.settle();
    SECTION("and also on a note when the setting says so") {
        r.session->settings().set("input.rightClickNotes", "menu");
        r.click(r.at(0.5 * kStep, 60), kRight);
        CHECK(r.text() == "60@0+240");
        CHECK(r.selected() == "60@0+240");
        CHECK_FALSE(r.menu().empty());
    }
}

TEST_CASE("the eraser and the mute tool wipe over notes") {
    Rig r;
    r.open({{0, kStep, 60}, {kStep, kStep, 60}, {2 * kStep, kStep, 60}});
    r.key("7");
    CHECK(r.editor().rollTool == Tool::mute);
    r.drag(r.at(0.5 * kStep, 60), r.at(1.5 * kStep, 60));
    CHECK(r.notes()[0].muted);
    CHECK(r.notes()[1].muted);
    CHECK_FALSE(r.notes()[2].muted);
    r.drag(r.at(1.5 * kStep, 60), r.at(2.5 * kStep, 60));    // the first one decides: this wipe lets them sound
    CHECK_FALSE(r.notes()[1].muted);
    CHECK_FALSE(r.notes()[2].muted);
    r.key("5");
    CHECK(r.editor().rollTool == Tool::erase);
    r.drag(r.at(0.5 * kStep, 60), r.at(1.5 * kStep, 60));
    CHECK(r.text() == "60@480+240");
}

// ------------------------------------------------------------------------------------------ split
TEST_CASE("scissors and Alt-click cut notes in two") {
    Rig r;
    r.open({{0, 8 * kStep, 60}, {0, 8 * kStep, 64}});
    SECTION("Alt-click, at the nearest line") {
        r.click(r.at(3.2 * kStep, 60), kAlt);
        CHECK(r.text() == "60@0+720 64@0+1920 60@720+1200");
    }
    SECTION("all selected ones") {
        r.select({0, 1});
        r.click(r.at(3.2 * kStep, 60), kAlt);
        CHECK(r.text() == "60@0+720 64@0+720 60@720+1200 64@720+1200");
        CHECK(r.editor().notes.size() == 4);
    }
    SECTION("the tool") {
        r.key("3");
        const auto before = r.steps();
        r.click(r.at(4.1 * kStep, 64));
        CHECK(r.text() == "60@0+1920 64@0+960 64@960+960");
        CHECK(r.steps() == before + 1);
    }
    SECTION("a line through several notes") {
        r.key("3");
        r.drag(r.at(4.0 * kStep, 65), r.at(4.0 * kStep + 5, 59));
        CHECK(r.text() == "60@0+960 64@0+960 60@960+960 64@960+960");
    }
}

// ----------------------------------------------------------------------------------------- select
TEST_CASE("a rubber band selects what it touches") {
    Rig r;
    r.open({{0, 4 * kStep, 60}, {8 * kStep, 4 * kStep, 62}, {16 * kStep, 4 * kStep, 64}});
    const auto drag = [&](double from, int low, double to, int high, int mods) { r.drag(r.at(from * kStep, low), r.at(to * kStep, high), mods); };
    SECTION("with the pencil and Ctrl") {
        drag(10.0, 65, 18.0, 61, kCtrl);
        CHECK(r.selected() == "62@1920+960 64@3840+960");
        drag(1.0, 58, 2.0, 61, kCtrl | kShift);
        CHECK(r.selected() == "60@0+960 62@1920+960 64@3840+960");
        drag(1.0, 57, 2.0, 61, kCtrl);
        CHECK(r.selected() == "60@0+960");
    }
    SECTION("with the select tool") {
        r.key("1");
        drag(6.0, 63, 10.0, 61, 0);
        CHECK(r.selected() == "62@1920+960");
        drag(6.0, 65, 18.0, 61, kCtrl);                      // turns around what is inside
        CHECK(r.selected() == "64@3840+960");
        drag(0.5, 58, 1.0, 61, kShift);
        CHECK(r.selected() == "60@0+960 64@3840+960");
        r.click(r.at(30.0 * kStep, 60));
        CHECK(r.selected().empty());
    }
    SECTION("Esc brings back what was selected") {
        r.select({0});
        r.press(r.at(6.0 * kStep, 63), kCtrl);
        r.move(r.at(18.0 * kStep, 65), kCtrl);
        CHECK(r.key("esc"));
        CHECK(r.selected() == "60@0+960");
        r.release();
    }
    CHECK(r.steps() == 2);
}

TEST_CASE("Shift and a drag across notes collects them") {
    Rig r;
    r.open({{0, 4 * kStep, 60}, {4 * kStep, 4 * kStep, 60}, {8 * kStep, 4 * kStep, 60}, {12 * kStep, 4 * kStep, 60}});
    r.drag(r.at(2.0 * kStep, 60), r.at(10.0 * kStep, 60), kShift);
    CHECK(r.selected() == "60@0+960 60@960+960 60@1920+960");
    CHECK(r.text() == "60@0+960 60@960+960 60@1920+960 60@2880+960");
}

// --------------------------------------------------------------------------------------- velocity
TEST_CASE("velocity is changed on the notes themselves") {
    Rig r;
    r.open({{0, 4 * kStep, 60, 60}, {4 * kStep, 4 * kStep, 62, 100}});
    r.select({0, 1});
    const auto before = r.steps();
    SECTION("by dragging with Ctrl and Shift") {
        const auto p = r.at(2.0 * kStep, 60);
        r.drag(p, {p.x, p.y - 20.0f}, kCtrl | kShift);
        CHECK(r.text(true) == "60@0+960v70 62@960+960v110");
        CHECK(r.steps() == before + 1);
        CHECK(r.editor().lastVelocity == 70);
    }
    SECTION("with Alt and the wheel, one undo step for a few turns") {
        r.wheel(r.at(2.0 * kStep, 60), 0.0f, 1.0f, kAlt);
        r.input.wheel(r.at(2.0 * kStep, 60).x, r.at(0, 60).y, 0.0f, 120.0f / 256.0f, juce::ModifierKeys(kAlt));
        CHECK(r.text(true) == "60@0+960v70 62@960+960v110");
        r.settle();
        r.wheel(r.at(2.0 * kStep, 60), 0.0f, -1.0f, kAlt | kShift);
        CHECK(r.text(true) == "60@0+960v69 62@960+960v109");
    }
}

// ----------------------------------------------------------------------------------------- others
TEST_CASE("the middle mouse button moves the picture, not the notes") {
    Rig r;
    r.open({{0, 4 * kStep, 60}});
    const double top = r.roll().rows.start();
    const auto p = r.at(2.0 * kStep, 60);
    r.drag(p, {p.x, p.y + 40.0f}, kMiddle);
    CHECK(r.text() == "60@0+960");
    CHECK(r.roll().rows.start() < top - 1.0);
}

TEST_CASE("a drag to the edge scrolls, and goes on where the pointer is") {
    Rig r;
    r.open({{0, 4 * kStep, 60}}, 16);
    const double before = r.roll().time.start();
    const RectF area = r.where("roll.notes");
    r.press(r.at(2.0 * kStep, 60));
    r.move({area.right() - 5.0f, r.at(0, 60).y});
    const Tick there = r.notes()[0].start;
    r.run(0.6);
    CHECK(r.roll().time.start() > before + 200.0);
    CHECK(r.notes()[0].start > there);
    r.release();
    CHECK(r.settle() < 5);
}

TEST_CASE("the brush, the pencil and the hand leave the same song with and without animations") {
    std::vector<std::string> results;
    for (const bool reduced : {false, true}) {
        Rig r;
        r.ui.reducedMotion = reduced;
        r.open({{0, 4 * kStep, 60}, {4 * kStep, 2 * kStep, 64}});
        r.drag(r.at(2.0 * kStep, 60), r.at(9.0 * kStep, 66));
        r.click(r.at(20.0 * kStep, 63));
        r.key("ctrl+a");
        r.key("up");
        r.key("q");
        r.drag(r.at(10.0 * kStep, 67), r.at(14.0 * kStep, 60), kAlt);
        r.key("ctrl+d");
        r.click(r.at(14.0 * kStep, 60), kRight);
        r.key("ctrl+z");
        results.push_back(r.text(true));
        CHECK(r.settle() < 60);
    }
    CHECK(results[0] == results[1]);
    CHECK_FALSE(results[0].empty());
}
