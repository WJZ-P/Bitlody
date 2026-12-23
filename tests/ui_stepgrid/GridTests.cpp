// What mouse and keyboard do in the step grid: one gesture is one step for undo, and Esc takes it back.
#include "Rig.h"

#include "core/Edit.h"
#include "devices/chip/ChipInstruments.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

const std::string kEmpty = "----------------";

}  // namespace

TEST_CASE("a click switches a step on and off again") {
    Rig r;
    r.openDrums();
    const auto before = r.undoSteps();
    r.editor().lastVelocity = 90;
    r.click(r.at(kKickRow, 4));
    CHECK(r.row(kKick) == "----x-----------");
    CHECK(r.notes(kKick)[0].velocity == 90);
    CHECK(r.notes(kKick)[0].length == kStep);
    CHECK(r.undoSteps() == before + 1);
    r.click(r.at(kKickRow, 4));
    CHECK(r.row(kKick) == kEmpty);
    CHECK(r.undoSteps() == before + 2);
    REQUIRE(r.doc().undo());
    CHECK(r.row(kKick) == "----x-----------");
    r.click(r.at(kSnareRow, 0));
    CHECK(r.row(kSnare) == "x---------------");
}

TEST_CASE("a click on a dark step begins at once, a click on a lit one waits for the release") {
    Rig r;
    r.openDrums();
    r.press(r.at(kKickRow, 0));
    CHECK(r.row(kKick) == "x---------------");
    r.release();
    r.press(r.at(kKickRow, 0));
    CHECK(r.row(kKick) == "x---------------");              // could still become a drag
    r.release();
    CHECK(r.row(kKick) == kEmpty);
}

TEST_CASE("dragging sideways paints, and the first step decides whether it lights or clears") {
    Rig r;
    r.openDrums();
    const auto before = r.undoSteps();
    r.drag(r.at(kKickRow, 2), r.at(kKickRow, 9));
    CHECK(r.row(kKick) == "--xxxxxxxx------");
    CHECK(r.undoSteps() == before + 1);
    r.drag(r.at(kKickRow, 4), r.at(kKickRow, 12));
    CHECK(r.row(kKick) == "--xx------------");
    CHECK(r.undoSteps() == before + 2);
    // Leaving the row with the pointer changes nothing in the others.
    r.press(r.at(kKickRow, 8));
    r.move(r.at(kKickRow, 10));
    r.move(r.at(kSnareRow + 2, 12));
    r.release();
    CHECK(r.row(kKick) == "--xx----xxxxx---");
    CHECK(r.row(kSnare) == kEmpty);
    // A mouse that is faster than the frames leaves no holes.
    r.press(r.at(kSnareRow, 15));
    r.move(r.at(kSnareRow, 1));
    r.release();
    CHECK(r.row(kSnare) == "-xxxxxxxxxxxxxxx");
}

TEST_CASE("the right button clears, also along a drag through several rows") {
    Rig r;
    r.openDrums();
    for (int row = 0; row < 4; ++row) r.drag(r.at(row, 0), r.at(row, 15));
    const auto before = r.undoSteps();
    r.click(r.at(kKickRow, 3), kRight);
    CHECK(r.row(kKick) == "xxx-xxxxxxxxxxxx");
    CHECK(r.menu().empty());
    r.press(r.at(0, 8), kRight);
    r.move(r.at(3, 8), kRight);
    r.release(kRight);
    for (int row = 0; row < 4; ++row) CHECK(r.row(drumPads()[static_cast<std::size_t>(row)].note)[8] == '-');
    CHECK(r.undoSteps() == before + 2);
    r.click(r.at(kKickRow, 3), kRight);                     // dark already
    CHECK(r.undoSteps() == before + 2);
}

TEST_CASE("dragging up and down sets the velocity") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0, kStep, 60);
    const auto before = r.undoSteps();
    const auto p = r.at(kKickRow, 0);
    r.drag(p, {p.x, p.y - 40.0f});
    CHECK(r.notes(kKick)[0].velocity == 80);
    CHECK(r.undoSteps() == before + 1);
    CHECK(r.editor().lastVelocity == 80);
    r.drag(p, {p.x + 2.0f, p.y - 400.0f});
    CHECK(r.notes(kKick)[0].velocity == 127);
    r.drag(p, {p.x, p.y + 900.0f});
    CHECK(r.notes(kKick)[0].velocity == 1);

    // From a dark one: lit and set in one go.
    const auto steps = r.undoSteps();
    r.editor().lastVelocity = 100;
    const auto dark = r.at(kSnareRow, 3);
    r.drag(dark, {dark.x, dark.y + 60.0f});
    CHECK(r.row(kSnare) == "---x------------");
    CHECK(r.notes(kSnare)[0].velocity == 70);
    CHECK(r.undoSteps() == steps + 1);
}

TEST_CASE("the wheel with Alt changes the velocity, and turning it for a while is one step for undo") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0, kStep, 60);
    const auto before = r.undoSteps();
    r.input.move(r.at(kKickRow, 0).x, r.at(kKickRow, 0).y);
    for (int i = 0; i < 3; ++i) {
        r.input.wheel(r.at(kKickRow, 0).x, r.at(kKickRow, 0).y, 0.0f, 120.0f / 256.0f, juce::ModifierKeys(kAlt));
        r.frame();
    }
    CHECK(r.notes(kKick)[0].velocity == 75);
    CHECK(r.undoSteps() == before + 1);
    r.run(1.5);
    r.wheel(r.at(kKickRow, 0), 0.0f, -1.0f, kAlt | kShift);
    CHECK(r.notes(kKick)[0].velocity == 74);
    CHECK(r.undoSteps() == before + 2);
    // The plain wheel never changes values.
    r.wheel(r.at(kKickRow, 0), 0.0f, -1.0f);
    CHECK(r.notes(kKick)[0].velocity == 74);
}

TEST_CASE("Alt and a click repeat a step") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0);
    r.click(r.at(kKickRow, 0), kAlt);
    CHECK(r.notes(kKick).size() == 2);
    r.click(r.at(kKickRow, 0), kAlt);
    r.click(r.at(kKickRow, 0), kAlt);
    CHECK(r.notes(kKick).size() == 4);
    CHECK(r.notes(kKick)[1].start == kStep / 4);
    r.click(r.at(kKickRow, 0), kAlt);
    CHECK(r.notes(kKick).size() == 1);
}

TEST_CASE("Esc and the other button take a drag back") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0, kStep, 60);
    const auto before = r.undoSteps();
    r.press(r.at(kSnareRow, 2));
    r.move(r.at(kSnareRow, 9));
    CHECK(r.row(kSnare) == "--xxxxxxxx------");
    CHECK(r.key("esc"));
    CHECK(r.row(kSnare) == kEmpty);
    r.move(r.at(kSnareRow, 12));                            // the button is still down: nothing more happens
    r.release();
    CHECK(r.row(kSnare) == kEmpty);
    CHECK(r.undoSteps() == before);

    const auto p = r.at(kKickRow, 0);
    r.press(p);
    r.move({p.x, p.y - 50.0f});
    CHECK(r.notes(kKick)[0].velocity > 60);
    r.move({p.x, p.y - 60.0f}, kRight);
    CHECK(r.notes(kKick)[0].velocity == 60);
    r.release();
    CHECK(r.row(kKick) == "x---------------");              // and it was no click either
    CHECK(r.undoSteps() == before);
}

// ----------------------------------------------------------------------------------------- selection
TEST_CASE("a frame selects steps, and they move, copy and go together") {
    Rig r;
    r.openDrums();
    for (const Tick at : {0, 4, 8}) r.note(kKick, at * kStep);
    r.note(kSnare, 4 * kStep);
    const auto before = r.undoSteps();
    const auto a = r.at(0, 3), b = r.at(1, 9);
    r.drag({a.x - 12.0f, a.y - 12.0f}, b, kCtrl);
    CHECK(r.selected() == 3);
    CHECK(r.undoSteps() == before);                         // looking at things is no change of the song

    r.drag(r.at(0, 4), r.at(0, 6));
    CHECK(r.row(kKick) == "x-----x---x-----");
    CHECK(r.row(kSnare) == "------x---------");
    CHECK(r.selected() == 3);
    CHECK(r.undoSteps() == before + 1);

    r.drag(r.at(0, 6), r.at(1, 6), kAlt);                   // a row further down, as a copy
    CHECK(r.row(kKick) == "x-----x---x-----");
    CHECK(r.row(kSnare) == "------x---x-----");
    CHECK(r.undoSteps() == before + 2);

    CHECK(r.key("del"));
    CHECK(r.undoSteps() == before + 3);
    CHECK(r.selected() == 0);
    REQUIRE(r.doc().undo());
    REQUIRE(r.doc().undo());
    REQUIRE(r.doc().undo());
    CHECK(r.row(kKick) == "x---x---x-------");
    CHECK(r.row(kSnare) == "----x-----------");
}

TEST_CASE("moved steps stay inside of the pattern as a whole") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0);
    r.note(kKick, 2 * kStep);
    r.key("ctrl+a");
    CHECK(r.selected() == 2);
    r.drag(r.at(0, 2), r.at(0, 0));
    CHECK(r.row(kKick) == "x-x-------------");
    r.drag(r.at(0, 0), r.at(0, 15));
    CHECK(r.row(kKick) == "-------------x-x");
    r.press(r.at(0, 13));
    r.move(r.at(0, 5));
    CHECK(r.row(kKick) == "-----x-x--------");
    CHECK(r.key("esc"));
    CHECK(r.row(kKick) == "-------------x-x");
    r.release();
}

TEST_CASE("Ctrl and a click add a step to the selection or take it out") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0);
    r.note(kKick, 4 * kStep);
    r.click(r.at(0, 0), kCtrl);
    CHECK(r.selected() == 1);
    r.click(r.at(0, 4), kCtrl);
    CHECK(r.selected() == 2);
    r.click(r.at(0, 0), kCtrl);
    CHECK(r.selected() == 1);
    CHECK(r.row(kKick) == "x---x-----------");
    r.click(r.at(0, 9), kCtrl);                             // on nothing
    CHECK(r.selected() == 0);
}

TEST_CASE("selected steps share a change of velocity") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0, kStep, 40);
    r.note(kKick, 4 * kStep, kStep, 80);
    r.key("ctrl+a");
    const auto p = r.at(0, 0);
    r.drag(p, {p.x, p.y - 20.0f}, kCtrl | kShift);
    CHECK(r.notes(kKick)[0].velocity == 50);
    CHECK(r.notes(kKick)[1].velocity == 90);
}

// ------------------------------------------------------------------------------------------ keyboard
TEST_CASE("steps can be set without a mouse") {
    Rig r;
    r.openDrums();
    r.panel->grabKeyboardFocus();
    REQUIRE(r.key("right"));                                // the first key only shows the cursor
    REQUIRE(r.key("right"));
    REQUIRE(r.key("right"));
    REQUIRE(r.key("return"));
    CHECK(r.row(kKick) == "--x-------------");
    REQUIRE(r.key("down"));
    REQUIRE(r.key("shift+right"));
    REQUIRE(r.key("return"));
    CHECK(r.row(kSnare) == "------x---------");
    REQUIRE(r.key("alt+down"));
    CHECK(r.notes(kSnare)[0].velocity == r.editor().lastVelocity);
    const int soft = r.notes(kSnare)[0].velocity;
    REQUIRE(r.key("alt+shift+up"));
    CHECK(r.notes(kSnare)[0].velocity == soft + 1);
    REQUIRE(r.key("del"));
    CHECK(r.row(kSnare) == kEmpty);
    REQUIRE(r.key("up"));
    REQUIRE(r.key("up"));                                   // stays in the first row
    for (int i = 0; i < 7; ++i) REQUIRE(r.key("left"));     // around the edge
    REQUIRE(r.key("return"));
    CHECK(r.row(kKick) == "--x------------x");
}

TEST_CASE("the whole pattern can be moved by a step and put on the grid") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0);
    r.note(kSnare, 4 * kStep + 30);
    REQUIRE(r.key("ctrl+shift+left"));
    CHECK(r.row(kKick) == "---------------x");
    REQUIRE(r.key("ctrl+shift+right"));
    CHECK(r.row(kKick) == "x---------------");
    CHECK(r.notes(kSnare)[0].start == 4 * kStep + 30);
    REQUIRE(r.key("q"));
    CHECK(r.notes(kSnare)[0].start == 4 * kStep);
    const auto before = r.undoSteps();
    REQUIRE(r.key("alt+q"));
    CHECK(r.find("steps.quantize.strength") != nullptr);
    CHECK(r.key("esc"));
    CHECK(r.undoSteps() == before);
}

TEST_CASE("the keys of the grid choose the length of a step") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0);
    REQUIRE(r.key("4"));
    const auto grid = [&](const char* id) {
        auto* target = dynamic_cast<ShortcutTarget*>(r.panel.get());
        REQUIRE(target != nullptr);
        const auto action = target->actionFor(id);
        REQUIRE(action);
        action();
        r.settle();
    };
    grid("grid.32");
    CHECK(r.cells().cellArea(0, 1).x - r.cells().cellArea(0, 0).x < 40.0f);
    r.click(r.at(kKickRow, 1));
    CHECK(r.notes(kKick)[1].start == kTicksPerBeat / 8);
    CHECK(r.notes(kKick)[1].length == kTicksPerBeat / 8);
    grid("grid.triplets");
    grid("grid.16t");
    r.click(r.at(kSnareRow, 1));
    CHECK(r.notes(kSnare)[0].start == kTicksPerBeat / 6);
    grid("grid.adaptive");
    CHECK(r.panel->isShowing());
}

TEST_CASE("steps go through the clipboard that all editors share") {
    Rig r;
    const ClipId first = r.openDrums();
    const TrackId track = r.editor().track;
    const ClipId second = r.addClip(track, 4, 1);
    r.show(first);
    r.note(kKick, 0);
    r.note(kSnare, 4 * kStep);
    REQUIRE(r.key("ctrl+a"));
    REQUIRE(r.key("ctrl+c"));

    r.show(second);
    r.note(kKick, 0, kStep, 33);                            // in the way
    const auto before = r.undoSteps();
    REQUIRE(r.key("ctrl+v"));
    CHECK(r.row(kKick) == "x---------------");
    CHECK(r.row(kSnare) == "----x-----------");
    CHECK(r.notes(kKick).size() == 1);
    CHECK(r.notes(kKick)[0].velocity == 100);
    CHECK(r.undoSteps() == before + 1);
    CHECK(r.selected() == 2);

    // At the cursor when there is one.
    r.key("right");
    for (int i = 0; i < 8; ++i) r.key("right");
    REQUIRE(r.key("ctrl+v"));
    CHECK(r.row(kKick) == "x-------x-------");
    CHECK(r.row(kSnare) == "----x-------x---");

    REQUIRE(r.key("ctrl+x"));
    CHECK(r.row(kKick) == "x---------------");
    REQUIRE(r.key("ctrl+a"));
    REQUIRE(r.key("ctrl+d"));
    CHECK(r.row(kKick) == "x-------x-------");
    CHECK(r.row(kSnare) == "----x-------x---");
}

// --------------------------------------------------------------------------------------------- rows
TEST_CASE("the light of a row mutes it, and with Ctrl it plays alone") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0);
    r.note(kSnare, 4 * kStep);
    r.click("steps.row36.on");
    CHECK(r.notes(kKick)[0].muted);
    CHECK_FALSE(r.notes(kSnare)[0].muted);
    r.click("steps.row36.on");
    CHECK_FALSE(r.notes(kKick)[0].muted);

    r.click("steps.row38.on");                              // the snare is off before the solo
    r.click("steps.row36.on", kCtrl);
    CHECK_FALSE(r.notes(kKick)[0].muted);
    CHECK(r.notes(kSnare)[0].muted);
    r.click(r.at(2, 0));                                    // drawn while it is not heard
    CHECK(r.notes(drumPads()[2].note)[0].muted);
    r.click("steps.row36.on", kCtrl);
    CHECK_FALSE(r.notes(kKick)[0].muted);
    CHECK(r.notes(kSnare)[0].muted);                        // as it was
    CHECK_FALSE(r.notes(drumPads()[2].note)[0].muted);
}

TEST_CASE("an empty row can be muted before there is a step") {
    Rig r;
    r.openDrums();
    const auto before = r.undoSteps();
    r.click("steps.row36.on");
    CHECK(r.undoSteps() == before);
    r.click(r.at(kKickRow, 0));
    CHECK(r.notes(kKick)[0].muted);
}

TEST_CASE("the knobs of a row turn the pad of the drum machine") {
    Rig r;
    r.openDrums();
    const DeviceId drums = r.song().findTrack(r.editor().track)->devices[0]->id;
    const auto pad = [&] { return drumPadSettings(*r.song().findDevice(drums)->state)[0]; };
    const auto before = r.undoSteps();
    const RectF level = r.where("steps.row36.level");
    r.drag({level.cx(), level.cy()}, {level.cx(), level.cy() + 40.0f});
    CHECK(pad().level < -0.5);
    CHECK(r.undoSteps() == before + 1);
    const RectF pan = r.where("steps.row36.pan");
    r.drag({pan.cx(), pan.cy()}, {pan.cx(), pan.cy() - 40.0f});
    CHECK(pad().pan > 0.05);
    CHECK(r.undoSteps() == before + 2);
}

TEST_CASE("the menu of a row does what it says") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0);
    const auto pick = [&](const char* text) {
        r.click("steps.row36.name", kRight);
        REQUIRE_FALSE(r.menu().empty());
        r.choose(text);
    };
    pick("Every 4 steps");
    CHECK(r.row(kKick) == "x---x---x---x---");
    pick("One step later");
    CHECK(r.row(kKick) == "-x---x---x---x--");
    pick("One step earlier");
    CHECK(r.row(kKick) == "x---x---x---x---");
    pick("Copy row");
    r.click("steps.row38.name", kRight);
    r.choose("Paste into this row");
    CHECK(r.row(kSnare) == "x---x---x---x---");
    pick("Medium");
    CHECK(r.row(kKick) != "x---x---x---x---");
    pick("Only the velocities");
    pick("Clear row");
    CHECK(r.row(kKick) == kEmpty);
    r.click("steps.row36.name", kRight);
    CHECK_FALSE(Rig::item(r.menu(), "Clear row")->enabled);
    r.ui.overlay->close();
    r.settle();
    pick("Euclidean rhythm...");
    CHECK(r.find("steps.euclid.hits") != nullptr);
    CHECK(r.row(kKick) == "x---x---x---x---");              // begins with the common one
    const auto steps = r.undoSteps();
    const RectF hits = r.where("steps.euclid.hits");
    r.drag({hits.cx(), hits.cy()}, {hits.cx(), hits.cy() - 60.0f});
    CHECK(r.row(kKick) != "x---x---x---x---");
    CHECK(r.undoSteps() == steps);                          // all of it is one step
    r.key("esc");
    REQUIRE(r.doc().undo());
    CHECK(r.row(kKick) == kEmpty);
    pick("Mute");
    pick("Play alone");
}

TEST_CASE("every entry of the menus works or is greyed out") {
    Rig r;
    r.openDrums();
    r.ui.askAi = [](std::vector<std::string>, std::string) {};
    const std::function<int(const std::vector<MenuItem>&)> count = [&](const std::vector<MenuItem>& items) {
        int n = 0;
        for (const auto& i : items) {
            if (i.separator) continue;
            INFO(i.text);
            CHECK((!i.enabled || i.action || !i.submenu.empty()));
            n += 1 + count(i.submenu);
        }
        return n;
    };
    r.click("steps.row36.name", kRight);
    CHECK(count(r.menu()) > 15);
    r.ui.overlay->close();
    for (const char* id : {"steps.pattern", "steps.length", "steps.size", "steps.styles"}) {
        r.settle();
        INFO(id);
        r.click(id);
        CHECK(count(r.menu()) >= 4);
        r.ui.overlay->close();
    }
    r.settle();
    const RectF lane = r.where("steps.lane");
    r.click(gfx::Point{lane.x + 60.0f, lane.cy()}, kRight);
    CHECK(count(r.menu()) == 5);
}
