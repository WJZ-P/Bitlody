// Joint editing is based on the notes inside the box, never everything in the current clip.
#include "Rig.h"

#include "core/Diff.h"

#include <cmath>
#include <string>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

struct Voices {
    Rig r;
    ClipId a, b, lead, ghost;
    TrackId harmony;

    Voices() {
        a = r.open({{0, kStep, 69}, {kBar + 2 * kStep, 2 * kStep, 60, 91}}, 4);
        harmony = r.addTrack("Harmony");
        b = r.addClip(harmony, 1, 2, {{6 * kStep, 2 * kStep, 64, 74}});
        lead = r.addClip(r.addTrack("Melody"), 0, 4, {{kBar + 4 * kStep, kStep, 72}});
        ghost = r.addClip(r.addTrack("Reference"), 0, 4, {{kBar + 3 * kStep, kStep, 62}});
        REQUIRE(r.doc().edit(EditInfo("Offset"), [&](Project& p) -> Result<void> {
            p.editClip(b)->offset = 2 * kStep;
            return {};
        }).ok());
        r.command("ui_select", {{"clips", Json::array({a.str(), b.str(), lead.str()})}});
        r.editor().rollTool = Tool::select;
        r.editor().notify();
        r.settle();
    }
    const Note& note(ClipId id) const { return r.song().findClip(id)->midi->notes.back(); }
    gfx::Point at(double step, int pitch) const { return r.at(kBar + step * kStep, pitch); }
    void box() {
        r.drag(at(1, 66), at(7, 59));
        REQUIRE(r.roll().jointSelection());
        REQUIRE(r.editor().notesByClip() == NotesByClip{{a, {note(a).id}}, {b, {note(b).id}}});
    }
};

}  // namespace

TEST_CASE("a box selects by song time, reports ownership and leaves the melody and ghosts alone", "[joint]") {
    Voices v;
    Rig& r = v.r;
    v.box();
    const auto state = r.command("ui_state");
    CHECK(state.data.at("write_clip") == v.a.str());
    CHECK(state.data.at("participating_clips") == Json::array({v.a.str(), v.b.str(), v.lead.str()}));
    CHECK(state.data.at("notes_by_clip") == Json{{v.a.str(), Json::array({v.note(v.a).id.str()})}, {v.b.str(), Json::array({v.note(v.b).id.str()})}});
    CHECK(state.text.find("notes_by_clip") != std::string::npos);
    const auto before = r.doc().snapshot();
    const auto steps = r.steps();
    SECTION("drag either selected voice as a group") {
        const bool fromOther = GENERATE(false, true);
        const auto from = fromOther ? v.at(5, 64) : v.at(3, 60);
        const auto to = fromOther ? v.at(6, 66) : v.at(4, 62);
        r.press(from);
        r.move(to);
        CHECK(r.doc().snapshot() == before);
        r.release();
        REQUIRE(r.steps() == steps + 1);
        CHECK(v.note(v.a).pitch == 62);
        CHECK(v.note(v.b).pitch == 66);
        CHECK(v.note(v.a).start == kBar + 3 * kStep);
        CHECK(v.note(v.b).start == 7 * kStep);
        CHECK(v.note(v.a).length == 2 * kStep);
        CHECK(v.note(v.b).length == 2 * kStep);
        CHECK(r.editor().clip == v.a);
    }
    SECTION("the keyboard changes only the box") {
        CHECK(r.key("up"));
        CHECK(r.key("ctrl+right"));
        CHECK(r.key("alt+up"));
        CHECK(r.steps() == steps + 3);
        CHECK(v.note(v.a).pitch == 61);
        CHECK(v.note(v.b).pitch == 65);
        CHECK(v.note(v.a).start == kBar + 3 * kStep);
        CHECK(v.note(v.b).start == 7 * kStep);
        CHECK(v.note(v.a).velocity == 96);
        CHECK(v.note(v.b).velocity == 79);
        CHECK(r.notes().front().pitch == 69);
        CHECK(r.notes().front().start == 0);
        CHECK(r.notes().front().velocity == 100);
        CHECK(r.doc().undo());
        CHECK(r.doc().undo());
    }
    SECTION("AI uses the selection and gets one undo step") {
        r.ai("notes_edit_selection", {{"semitones", 2}});
        CHECK(v.note(v.a).pitch == 62);
        CHECK(v.note(v.b).pitch == 66);
        CHECK(v.note(v.a).start == kBar + 2 * kStep);
        CHECK(v.note(v.b).start == 6 * kStep);
    }
    SECTION("velocity lane shows a preview before committing to every selected voice") {
        const auto lane = r.panel->lanes().lanes().front()->areaIn(r.root);
        const float x = v.at(3, 60).x;
        r.press({x, lane.cy()});
        r.move({x, lane.y + 8.0f});
        CHECK(r.doc().snapshot() == before);
        r.release();
        CHECK(v.note(v.a).velocity == 127);
        CHECK(v.note(v.b).velocity == 127);
        CHECK(r.notes().front().velocity == 100);
    }
    SECTION("deleting leaves unselected notes intact") {
        REQUIRE(r.key("del"));
        REQUIRE(r.notes().size() == 1);
        CHECK(r.notes().front().pitch == 69);
        CHECK(r.song().findClip(v.b)->midi->notes.empty());
        CHECK(r.editor().notesByClip().empty());
    }
    CHECK(r.steps() == steps + 1);
    CHECK(r.song().findClip(v.lead)->midi.same(before->findClip(v.lead)->midi));
    CHECK(r.song().findClip(v.ghost)->midi.same(before->findClip(v.ghost)->midi));
    const auto after = r.doc().snapshot();
    for (int i = 0; i < 5; ++i) {
        REQUIRE(r.doc().undo());
        CHECK(diffProjects(*before, r.song()).empty());
        REQUIRE(r.doc().redo());
        CHECK(diffProjects(*after, r.song()).empty());
    }
    CHECK(r.toasts.empty());
}

TEST_CASE("a box can select only the other voice without changing the writing clip", "[joint]") {
    Voices v;
    auto& r = v.r;
    r.drag(v.at(3, 65), v.at(7, 63));
    CHECK(r.editor().notes.empty());
    REQUIRE(r.roll().jointSelection());
    const auto before = r.doc().snapshot();
    REQUIRE(r.key("down"));
    CHECK(v.note(v.b).pitch == 63);
    CHECK(r.song().findClip(v.a)->midi.same(before->findClip(v.a)->midi));
    CHECK(r.key("esc"));
    CHECK_FALSE(r.roll().hasSelection());
    r.command("ui_select", {{"notes_by_clip", {{v.b.str(), Json::array({v.note(v.b).id.str()})}}}});
    CHECK(r.roll().jointSelection());
    CHECK_FALSE(r.session->run("ui_select", {{"notes_by_clip", {{v.ghost.str(), Json::array({v.note(v.ghost).id.str()})}}}}));
    CHECK(r.editor().notesByClip().contains(v.b));
    r.command("ui_select", {{"notes", Json::array()}});
    CHECK_FALSE(r.roll().hasSelection());
}

TEST_CASE("a cancelled or stale cross-clip drag cannot publish a change", "[joint]") {
    Voices v;
    Rig& r = v.r;
    v.box();
    r.press(v.at(3, 60));
    r.move(v.at(6, 62));
    SECTION("Esc") { CHECK(r.key("esc")); }
    SECTION("AI edits one of the notes") { r.ai("notes_transpose", {{"clip", v.b.str()}, {"semitones", -3}}); }
    SECTION("one clip disappears") { r.command("clip_remove", {{"clip", v.b.str()}}); }
    SECTION("a new song can have matching ids") {
        r.doc().load(r.song());
        CHECK(r.editor().notesByClip().empty());
    }
    const auto before = r.doc().snapshot();
    const auto steps = r.steps();
    r.release();
    CHECK(r.doc().snapshot() == before);
    CHECK(r.steps() == steps);
    CHECK_FALSE(r.doc().inGroup());
}

TEST_CASE("a locked voice refuses the whole selection before any notes change", "[joint]") {
    Voices v;
    Rig& r = v.r;
    r.command("track_lock", {{"track", v.harmony.str()}});
    v.box();
    const auto before = r.doc().snapshot();
    const auto steps = r.steps();
    SECTION("keyboard") { CHECK(r.key("up")); }
    SECTION("gesture") { r.drag(v.at(3, 60), v.at(6, 62)); }
    CHECK_FALSE(r.toasts.empty());
    CHECK(r.doc().snapshot() == before);
    CHECK(r.steps() == steps);
}

TEST_CASE("coincident notes and loop passes in the same box each move exactly once", "[joint]") {
    Rig r;
    const auto a = r.open({{kBar + 2 * kStep, kStep, 60}}, 4);
    const auto b = r.addClip(r.addTrack("Loop"), 0, 4, {{2 * kStep, kStep, 60}});
    REQUIRE(r.doc().edit(EditInfo("Loop"), [&](Project& p) -> Result<void> {
        auto* clip = p.editClip(b);
        clip->loop = true;
        clip->loopLength = kBar;
        return {};
    }).ok());
    r.command("ui_select", {{"clips", Json::array({a.str(), b.str()})}});
    r.editor().rollTool = Tool::select;
    r.drag(r.at(kStep, 62), r.at(3 * kBar + 4 * kStep, 59));
    REQUIRE(r.editor().notesByClip().size() == 2);
    CHECK(r.editor().notesByClip().at(b).size() == 1);
    CHECK(r.key("up"));
    CHECK(r.notes().front().pitch == 61);
    CHECK(r.song().findClip(b)->midi->notes.front().pitch == 61);
}
