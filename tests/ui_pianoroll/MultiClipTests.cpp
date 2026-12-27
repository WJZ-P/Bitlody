// The arrangement selection supplies reference voices, never extra destinations for the pencil.
#include "Rig.h"

#include <array>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

TEST_CASE("a click on a participating note only switches target, even with ghost notes hidden") {
    Rig r;
    const ClipId a = r.open({{0, 2 * kStep, 60}}, 4);
    const TrackId harmony = r.addTrack("Harmony");
    const ClipId b = r.addClip(harmony, 1, 2, {{0, 2 * kStep, 62}});
    const ClipId c = r.addClip(r.addTrack("Lead"), 0, 4, {{0, kStep, 64}});
    const ClipId ghost = r.addClip(r.addTrack("Reference"), 1, 2, {{0, 2 * kStep, 62}});
    r.command("ui_select", {{"clips", Json::array({a.str(), b.str(), c.str()})}});
    r.select({0});
    const auto before = r.doc().snapshot();
    const auto steps = r.steps();
    const auto hit = r.at(kBar + kStep, 62);
    SECTION("brush over a coincident ghost") {
        r.roll().brush = true;
        r.drag(hit, r.at(kBar + 5 * kStep, 62));
    }
    SECTION("pencil with ghosts off") {
        r.editor().ghostNotes = false;
        r.editor().notify();
        r.hover(hit);
        CHECK(r.panel->notes().hintText().find("Harmony") != std::string::npos);
        r.click(hit);
    }
    SECTION("select tool") {
        r.editor().rollTool = Tool::select;
        r.click(hit);
    }
    SECTION("context menu cannot delete from another track") {
        r.click(hit, kRight);
        CHECK(r.editor().clip == a);
        REQUIRE(r.menu().size() == 1);
        r.choose("Write notes here");
    }
    REQUIRE(r.editor().clip == b);
    CHECK(r.editor().track == harmony);
    CHECK(r.editor().clips == std::vector<ClipId>{a, b, c});
    CHECK(r.editor().notes.empty());
    CHECK(r.doc().snapshot() == before);
    CHECK(r.steps() == steps);
    CHECK_FALSE(r.roll().participates(ghost));
    r.roll().brush = false;
    r.editor().rollTool = Tool::draw;
    r.click(r.at(4.5 * kStep, 63));
    CHECK(r.text() == "62@0+480 63@960+240");
    CHECK(r.steps() == steps + 1);
    for (const auto id : {a, c, ghost})
        CHECK(r.song().findClip(id)->midi.same(before->findClip(id)->midi));
    r.command("edit_undo");
    r.settle();
    CHECK(r.text() == "62@0+480");
    CHECK(r.editor().clip == b);
    CHECK(r.roll().multiClip());
    CHECK(r.steps() == steps);
}

TEST_CASE("a subpixel note can be clicked anywhere in its visible width") {
    Rig r;
    const ClipId a = r.open({{0, kStep, 60}}, 32);
    const ClipId b = r.addClip(r.addTrack("Short notes"), 8, 2, {{0, 30, 62}});
    r.command("ui_select", {{"clips", Json::array({a.str(), b.str()})}});
    const auto before = r.doc().snapshot();
    REQUIRE(r.roll().time.scale() * 30.0 < 1.0);
    auto p = r.at(8 * kBar, 62);
    p.x += 2.0f;
    r.click(p);
    CHECK(r.editor().clip == b);
    CHECK(r.doc().snapshot() == before);
    r.click(p);
    CHECK(r.doc().snapshot() == before);
    r.roll().time.zoomAt(4.0, 0.0, false);
    r.roll().time.scrollTo(r.roll().time.high(), false);
    const double start = r.roll().time.start();
    r.roll().switchClip(a);
    CHECK(r.roll().time.start() == Catch::Approx(start));
}

TEST_CASE("reopening the same group on the second press restores its absolute viewport") {
    Rig r;
    const ClipId a = r.open({{0, kStep, 60}}, 4);
    const ClipId b = r.addClip(r.addTrack(), 2, 4, {{0, kStep, 66}});
    const Json both = Json::array({a.str(), b.str()});
    r.command("ui_select", {{"clips", both}});
    r.roll().time.place(1600.0, 0.1, false);
    r.roll().rows.place(60.0, 12.0, false);
    r.show(b);
    r.command("ui_select", {{"clips", both}, {"clip", b.str()}});
    r.settle();
    CHECK(r.roll().time.start() == Catch::Approx(1600.0));
    CHECK(r.roll().time.scale() == Catch::Approx(0.1));
    CHECK(r.roll().rows.start() == Catch::Approx(60.0));
    CHECK(r.roll().rowHeight() == Catch::Approx(12.0));
}

TEST_CASE("coincident notes prefer the current clip before and after switching") {
    Rig r;
    const ClipId a = r.open({{kBar, 2 * kStep, 61}}, 3);
    const ClipId b = r.addClip(r.addTrack(), 1, 2, {{0, 2 * kStep, 61}});
    r.command("ui_select", {{"clips", Json::array({a.str(), b.str()})}});
    const auto before = r.doc().snapshot();
    const auto at = r.at(kBar + kStep, 61);
    for (const auto id : {a, b}) {
        r.roll().switchClip(id);
        r.click(at);
        CHECK(r.editor().clip == id);
        CHECK(r.editor().notes == std::vector<NoteId>{r.song().findClip(id)->midi->notes.front().id});
        CHECK(r.doc().snapshot() == before);
    }
}

TEST_CASE("an offset loop uses the same partial passes as playback for drawing and switching") {
    Rig r;
    const ClipId a = r.open({{0, kStep, 60}}, 4);
    const ClipId b = r.addClip(r.addTrack(), 1, 2, {{0, kStep, 61}, {3 * kStep, 3 * kStep, 62}, {kBar - kStep, 2 * kStep, 64}});
    REQUIRE(r.doc().edit(EditInfo("Trim and loop"), [&](Project& p) -> Result<void> {
        Clip& clip = *p.editClip(b);
        clip.loop = true;
        clip.loopLength = kBar;
        clip.offset = 2 * kStep;
        clip.length = 2 * kBar + 2 * kStep;
        return {};
    }).ok());
    r.command("ui_select", {{"clips", Json::array({a.str(), b.str()})}});
    REQUIRE(r.roll().participants().size() == 2);
    const auto& part = r.roll().participants().back();
    REQUIRE(part.clip->id == b);
    std::vector<std::array<Tick, 3>> playback, drawn;
    visitClipNotes(*part.clip, [&](const Note& n, Tick start, Tick length) { playback.push_back({n.pitch, start, length}); });
    roll::Roll::visitPart(part, 0, 4 * kBar, [&](const roll::Shown& s) { drawn.push_back({s.note->pitch, s.start, s.length}); });
    CHECK(drawn == playback);
    const auto before = r.doc().snapshot();
    r.click(r.at(2 * kBar + 1.5 * kStep, 62));
    REQUIRE(r.editor().clip == b);
    CHECK(r.doc().snapshot() == before);
    CHECK(r.roll().time.start() == Catch::Approx(0.0).margin(0.001));
    r.click(r.at(kBar + 5.5 * kStep, 63));
    CHECK(r.text() == "61@0+240 62@720+720 63@1680+240 64@3600+480");
    CHECK(r.song().findClip(a)->midi.same(before->findClip(a)->midi));
    r.command("edit_undo");
    CHECK(r.text() == "61@0+240 62@720+720 64@3600+480");
}

TEST_CASE("leaving a joint view restores the clip's own scroll and zoom") {
    Rig r;
    const ClipId a = r.open({{0, kStep, 60}}, 4);
    const ClipId b = r.addClip(r.addTrack(), 8, 1, {{0, kStep, 66}});
    r.show(a);
    r.roll().time.place(1300.0, 0.15, false);
    r.roll().rows.place(50.0, 13.0, false);
    r.command("ui_select", {{"clips", Json::array({a.str(), b.str()})}});
    REQUIRE(r.roll().multiClip());
    CHECK(r.roll().time.end() == Catch::Approx(9.0 * kBar));
    r.command("clip_remove", {{"clip", b.str()}});
    r.settle();
    CHECK_FALSE(r.roll().multiClip());
    r.roll().switchClip(b);
    CHECK(r.editor().clip == a);
    CHECK(r.roll().time.start() == Catch::Approx(1300.0));
    CHECK(r.roll().time.scale() == Catch::Approx(0.15));
    CHECK(r.roll().rows.start() == Catch::Approx(50.0));
    CHECK(r.roll().rowHeight() == Catch::Approx(13.0));
    CHECK(r.toasts.empty());
}
