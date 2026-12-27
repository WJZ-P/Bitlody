// Drawing: the pencil, the brush, chord stamps, and what happens to the notes and to the clip around new notes.
#include "Rig.h"

#include "ui/pianoroll/Actions.h"
#include "ui/pianoroll/Chords.h"

using namespace bitlody;
using namespace bitlody::testing;

namespace {

const roll::ChordShape* shape(const std::string& id) {
    for (const auto& s : roll::chordShapes())
        if (id == s.id) return &s;
    FAIL("no chord " << id);
    return nullptr;
}

}  // namespace

TEST_CASE("a click with the pencil adds a note to the cell under the pointer") {
    Rig r;
    r.open({});
    r.editor().lastLength = 2 * kStep;
    r.editor().lastVelocity = 90;
    const auto before = r.steps();
    r.click(r.at(5.8 * kStep, 64));
    CHECK(r.text(true) == "64@1200+480v90");             // the start of the cell, with the length and velocity used last
    CHECK(r.selected() == "64@1200+480");
    CHECK(r.steps() == before + 1);
    r.command("edit_undo");
    CHECK(r.text().empty());
    CHECK(r.selected().empty());
}

TEST_CASE("while the button is held the new note follows the pointer") {
    Rig r;
    r.open({});
    const auto before = r.steps();
    r.press(r.at(4.2 * kStep, 60));
    CHECK(r.text() == "60@960+240");                     // is there at once, not only on release
    r.move(r.at(4.2 * kStep, 64));
    CHECK(r.text() == "64@960+240");                     // up and down: the pitch
    r.move(r.at(7.9 * kStep, 62));
    CHECK(r.text() == "62@960+960");                     // left and right: the length, on the grid
    r.move(r.at(4.1 * kStep, 62));
    CHECK(r.text() == "62@960+240");                     // never shorter than one step
    r.move(r.at(6.0 * kStep + 100, 62), kShift);
    CHECK(r.notes()[0].length > 500);                    // without the grid
    CHECK(r.notes()[0].length < 620);
    r.move(r.at(6.1 * kStep, 62));
    r.release();
    CHECK(r.text() == "62@960+480");
    CHECK(r.steps() == before + 1);
    CHECK(r.editor().lastLength == 480);                 // the next note gets this length
    r.click(r.at(10.5 * kStep, 60));
    CHECK(r.text() == "62@960+480 60@2400+480");
}

TEST_CASE("a pencil that trembles does not change the length") {
    Rig r;
    r.open({});
    r.editor().lastLength = 4 * kStep;
    const auto p = r.at(4.5 * kStep, 60);
    r.press(p);
    r.move({p.x + 5.0f, p.y + 1.0f});
    r.release();
    CHECK(r.text() == "60@960+960");
}

TEST_CASE("Esc takes a note back that is being drawn") {
    Rig r;
    r.open({{0, kStep, 60}});
    const auto before = r.steps();
    const ProjectPtr song = r.doc().snapshot();
    r.press(r.at(4.2 * kStep, 64));
    r.move(r.at(9.0 * kStep, 66));
    CHECK(r.key("esc"));
    CHECK(r.text() == "60@0+240");
    CHECK(r.steps() == before);
    CHECK_FALSE(r.doc().canRedo());
    r.move(r.at(12.0 * kStep, 70));                      // the button is still down
    r.release();
    CHECK(r.text() == "60@0+240");
    CHECK(r.doc().project().findClip(r.editor().clip)->length == song->findClip(r.editor().clip)->length);
}

TEST_CASE("the other mouse button cancels a drag") {
    Rig r;
    r.open({{0, 4 * kStep, 60}});
    r.press(r.at(2.0 * kStep, 60));
    r.move(r.at(6.0 * kStep, 60));
    CHECK(r.text() == "60@960+960");
    r.press(r.at(6.0 * kStep, 60), kRight);
    CHECK(r.text() == "60@0+960");
    r.release(kRight);
    CHECK(r.text() == "60@0+960");
}

TEST_CASE("notes on one pitch never overlap after a gesture") {
    SECTION("the note before is cut off") {
        Rig r;
        r.open({{0, 8 * kStep, 60}});
        r.editor().rollTool = Tool::select;
        r.editor().lastLength = kStep;
        r.open({{0, 8 * kStep, 60}, {20 * kStep, kStep, 60}});
        r.editor().rollTool = Tool::draw;
        r.drag(r.at(20.5 * kStep, 60), r.at(4.5 * kStep, 60));
        CHECK(r.text() == "60@0+960 60@960+240");
    }
    SECTION("a note that lies exactly there gives way") {
        Rig r;
        r.open({{4 * kStep, kStep, 60, 30}, {8 * kStep, 2 * kStep, 60, 100}});
        r.drag(r.at(9.0 * kStep, 60), r.at(5.0 * kStep, 60));
        CHECK(r.text(true) == "60@960+480v100");
    }
    SECTION("overlaps that were there before and have nothing to do with it stay") {
        Rig r;
        r.open({{0, 8 * kStep, 60}, {4 * kStep, 8 * kStep, 60}, {0, kStep, 70}});
        r.drag(r.at(0.5 * kStep, 70), r.at(4.5 * kStep, 70));
        CHECK(r.text() == "60@0+1920 60@960+1920 70@960+240");
    }
}

TEST_CASE("the clip grows by whole bars for notes behind its end") {
    Rig r;
    const TrackId track = r.addTrack();
    const ClipId first = r.addClip(track, 0, 2, {});
    r.addClip(track, 5, 1, {});
    r.show(first);
    r.roll().time.zoomAt(0.25, 0.0, false);                  // so that six bars are in view
    r.click(r.at(3 * kBar + 10, 60));
    CHECK(r.text() == "60@11520+240");
    CHECK(r.clip().length == 4 * kBar);
    SECTION("but not into the next one") {
        r.editor().lastLength = 4 * kBar;
        r.click(r.at(4 * kBar + 10, 62));
        CHECK(r.clip().length == 5 * kBar);
        const auto notes = r.text();
        r.click(r.at(5 * kBar + kStep, 62));                 // this belongs to the other clip
        CHECK(r.text() == notes);
    }
    SECTION("and undo shortens it again") {
        r.command("edit_undo");
        CHECK(r.clip().length == 2 * kBar);
    }
}

TEST_CASE("in a loop all passes show the same notes, and all of them can be edited") {
    Rig r(900, 580);                                          // keep pitch 70 in view above the clip's middle C
    const ClipId clip = r.addClip(r.addTrack(), 0, 1, {{0, kStep, 60}});
    r.command("clip_loop", {{"clip", clip.str()}, {"length", "1 bar"}, {"end", "4"}});
    r.show(clip);
    REQUIRE(r.clip().loop);
    r.click(r.at(kBar + 4.5 * kStep, 64));                   // in the second pass
    CHECK(r.text() == "60@0+240 64@960+240");
    r.click(r.at(2 * kBar + 0.5 * kStep, 60), kRight);       // and the third
    CHECK(r.text() == "64@960+240");
    CHECK(r.clip().length == 3 * kBar);
    r.drag(r.at(kBar + 4.5 * kStep, 64), r.at(kBar + 40 * kStep, 64));
    CHECK(r.text() == "64@3600+240");                        // stops at the end of the loop
    r.click(r.at(3 * kBar + kStep, 70));                     // behind the clip: it does not grow
    CHECK(r.text() == "64@3600+240");
    CHECK(r.clip().length == 3 * kBar);
}

TEST_CASE("the brush fills every cell it passes, on the row where it began") {
    Rig r;
    r.open({{2 * kStep, kStep, 62}});
    CHECK(r.key("0"));
    REQUIRE(r.roll().brush);
    const auto before = r.steps();
    r.drag(r.at(0.5 * kStep, 62), r.at(4.5 * kStep, 65));
    CHECK(r.text() == "62@0+240 62@240+240 62@480+240 62@720+240 62@960+240");      // the note that was there stays as it was
    CHECK(r.steps() == before + 1);
    r.command("edit_undo");
    CHECK(r.text() == "62@480+240");
    SECTION("with Shift it follows the pitch and replaces what is in the column") {
        r.drag(r.at(2.5 * kStep, 64), r.at(4.5 * kStep, 66), kShift);
        CHECK(r.text() == "64@480+240 65@720+240 66@960+240");
    }
    SECTION("fast movements leave no gaps") {
        r.press(r.at(8.5 * kStep, 60));
        r.move(r.at(30.5 * kStep, 60));
        r.release();
        CHECK(r.notes().size() == 24);
    }
    CHECK(r.key("8"));
    CHECK_FALSE(r.roll().brush);
}

TEST_CASE("a chord stamp sets a whole chord once, or again and again when it is pinned") {
    Rig r(900, 540);                                          // room for A3 below the centre of an empty clip
    r.open({});
    r.editor().lastLength = kStep;
    r.roll().stamp = shape("minor");
    const auto before = r.steps();
    r.click(r.at(0.5 * kStep, 57));
    CHECK(r.text() == "57@0+240 60@0+240 64@0+240");
    CHECK(r.selected() == "57@0+240 60@0+240 64@0+240");
    CHECK(r.steps() == before + 1);
    CHECK(r.roll().stamp == nullptr);
    r.roll().stamp = shape("minor");
    r.roll().stampStays = true;
    r.click(r.at(4.5 * kStep, 57));
    r.click(r.at(8.5 * kStep, 57));
    CHECK(r.notes().size() == 9);
    CHECK(r.roll().stamp != nullptr);
}

TEST_CASE("with scale snap only notes of the scale are drawn") {
    Rig r;
    r.command("key_set", {{"key", "C major"}});
    r.open({});
    r.editor().scaleSnap = true;
    r.click(r.at(0.5 * kStep, 61));
    REQUIRE(r.notes().size() == 1);
    CHECK((r.notes()[0].pitch == 60 || r.notes()[0].pitch == 62));
}

TEST_CASE("the select tool draws with a double click or while Alt lends the pencil") {
    Rig r;
    r.open({});
    r.editor().rollTool = Tool::select;
    r.click(r.at(4.5 * kStep, 60));
    CHECK(r.text().empty());
    r.click(r.at(4.5 * kStep, 60), 0, 2);
    CHECK(r.text() == "60@960+240");
    r.click(r.at(8.5 * kStep, 60), kAlt);
    CHECK(r.text() == "60@960+240 60@1920+240");
}

TEST_CASE("a clip that begins between two grid lines takes a note at its very start") {
    Rig r;
    ClipId id = r.addClip(r.addTrack(), 0, 4, {});
    REQUIRE(r.doc().edit(EditInfo("Test"), [&](Project& p) -> Result<void> {
        Clip* c = p.editClip(id);
        c->start = 100;
        c->length = 2 * kBar;
        return {};
    }).ok());
    r.show(id);
    r.click(r.at(20, 60));
    REQUIRE(r.notes().size() == 1);
    CHECK(r.notes()[0].start == 0);
}
