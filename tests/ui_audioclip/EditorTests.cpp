// What mouse and keyboard do in the audio editor: one gesture is one step for undo, and Esc takes it back.
#include "Rig.h"

#include "core/Edit.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"

#include <algorithm>
#include <cmath>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

TEST_CASE("the ends of the window change the range of the clip") {
    Rig r;
    r.open();
    REQUIRE(r.clip().length == 4 * kBar);
    const auto before = r.undoSteps();
    const float y = r.at(kBar).y;
    r.drag({r.xOf(5 * kBar) - 2.0f, y}, {r.xOf(3 * kBar) - 2.0f, y});
    CHECK(r.clip().end() == 3 * kBar);                      // on a line
    CHECK(r.undoSteps() == before + 1);
    r.drag({r.xOf(kBar) + 2.0f, y}, {r.xOf(2 * kBar) + 3.0f, y});
    CHECK(r.clip().start == 2 * kBar);
    CHECK(r.audio().offsetSeconds == Approx(2.0));
    CHECK(r.undoSteps() == before + 2);

    r.press({r.xOf(3 * kBar) - 2.0f, y});
    r.move({r.xOf(4 * kBar), y});
    CHECK(r.clip().end() == 4 * kBar);
    CHECK(r.key("esc"));
    CHECK(r.clip().end() == 3 * kBar);
    r.release();
    CHECK(r.undoSteps() == before + 2);
}

TEST_CASE("a clip pulled over its neighbour gives it back on the way back") {
    Rig r;
    const ClipId id = r.open();
    r.command("clip_split", {{"clip", id.str()}, {"at", "4:1"}});
    r.show(id);
    REQUIRE(r.song().tracks[0]->clips.size() == 2);
    const float y = r.at(kBar).y, x = r.xOf(3 * kBar) - 2.0f;
    r.press({x, y});
    r.move({r.xOf(5 * kBar), y});
    r.move({x, y});
    r.release();
    REQUIRE(r.song().tracks[0]->clips.size() == 2);
    CHECK(r.song().tracks[0]->clips[1]->start == 3 * kBar);
    CHECK(r.song().tracks[0]->clips[1]->end() == 5 * kBar);
}

TEST_CASE("slipping moves the recording under the clip") {
    Rig r;
    const ClipId id = r.open();
    REQUIRE(r.doc().edit(EditInfo("Test"), [&](Project& p) -> Result<void> {
        const auto moved = edit::resizeClip(p, id, edit::Edge::end, 2 * kBar);
        return moved ? Result<void>() : Result<void>(moved.error());
    }));
    r.settle();
    const float perSecond = (r.xOf(2 * kBar) - r.xOf(kBar)) / 2.0f;
    const RectF title = r.wave().windowArea(), in = r.wave().areaIn(r.root);
    const gfx::Point grab{in.x + title.cx(), in.y + title.y + 6.0f};
    r.drag(grab, {grab.x + perSecond, grab.y});
    CHECK(r.audio().offsetSeconds == Approx(1.0).margin(0.03));
    CHECK(r.clip().start == kBar);
    CHECK(r.clip().length == kBar);

    const auto wave = r.at(kBar + kTicksPerBeat * 2);
    r.drag(wave, {wave.x + perSecond * 0.5f, wave.y}, kCtrl | kAlt);        // the wave itself: the other way round
    CHECK(r.audio().offsetSeconds == Approx(0.5).margin(0.05));
    REQUIRE(r.doc().undo());
    REQUIRE(r.doc().undo());
    CHECK(r.audio().offsetSeconds == 0.0);
}

TEST_CASE("fades have handles in the corners") {
    Rig r;
    r.open();
    const RectF in = r.wave().areaIn(r.root), window = r.wave().windowArea();
    const float y = in.y + window.y + audioclip::WaveView::kStrip + 9.5f;
    const gfx::Point left{r.xOf(kBar) + 10.0f, y};
    const auto before = r.undoSteps();
    r.drag(left, {left.x + r.xOf(2 * kBar) - r.xOf(kBar), y});
    CHECK(r.audio().fadeIn == Approx(kBar).margin(kTicksPerBeat / 2));
    CHECK(r.undoSteps() == before + 1);
    const float handle = r.xOf(kBar + r.audio().fadeIn);
    r.click(gfx::Point{handle, y}, 0, 2);
    CHECK(r.audio().fadeIn == 0);
    const auto steps = r.undoSteps();
    r.click(left, 0, 2);
    CHECK(r.undoSteps() == steps);                          // there was none
    const gfx::Point right{r.xOf(5 * kBar) - 10.0f, y};
    r.drag(right, {right.x - 100.0f, y});
    CHECK(r.audio().fadeOut > 0);
}

TEST_CASE("the gain follows the hand, the wheel and the knob") {
    Rig r;
    r.open();
    const auto before = r.undoSteps();
    const auto p = r.at(2 * kBar);
    r.drag(p, {p.x, p.y - 30.0f}, kCtrl | kShift);
    CHECK(r.audio().gainDb == Approx(6.0));
    CHECK(r.undoSteps() == before + 1);
    r.wheel(p, 0.0f, 1.0f, kAlt);
    CHECK(r.audio().gainDb == Approx(6.5));
    r.wheel(p, 0.0f, -1.0f);                                // never without the key
    CHECK(r.audio().gainDb == Approx(6.5));
    const RectF in = r.wave().areaIn(r.root), window = r.wave().windowArea();
    r.click(gfx::Point{in.x + window.cx(), in.y + window.bottom() - 5.0f}, 0, 2);
    CHECK(r.audio().gainDb == 0.0);
    const RectF knob = r.where("audio.gain");
    r.drag({knob.cx(), knob.cy() - 6.0f}, {knob.cx(), knob.cy() + 24.0f});
    CHECK(r.audio().gainDb < -0.5);
}

TEST_CASE("a click puts the playhead there, a drag selects") {
    Rig r;
    r.open();
    const auto before = r.undoSteps();
    r.click(r.at(3 * kBar));
    r.session->engine().pump(64);
    CHECK(r.session->engine().transport().tick == Approx(3.0 * kBar).margin(12.0));
    r.drag(r.at(2 * kBar), r.at(3 * kBar));
    CHECK(r.isShown("audio.part.crop"));
    CHECK(r.undoSteps() == before);
    SECTION("keep only the selection") {
        r.click("audio.part.crop");
        CHECK(r.clip().start == 2 * kBar);
        CHECK(r.clip().length == kBar);
        CHECK(r.audio().offsetSeconds == Approx(2.0));
    }
    SECTION("delete it") {
        CHECK(r.key("del"));
        CHECK(r.song().tracks[0]->clips.size() == 2);
        CHECK(r.clip().length == kBar);
    }
    SECTION("mute it") {
        r.click("audio.part.mute");
        CHECK(r.song().tracks[0]->clips.size() == 3);
        CHECK(r.clip().muted);
        CHECK(r.clip().start == 2 * kBar);
    }
    SECTION("cut it out") {
        r.click("audio.part.split");
        CHECK(r.song().tracks[0]->clips.size() == 3);
        CHECK_FALSE(r.clip().muted);
    }
    CHECK(r.undoSteps() == before + 1);
    CHECK_FALSE(r.isShown("audio.part.crop"));
    REQUIRE(r.doc().undo());
    CHECK(r.song().tracks[0]->clips.size() == 1);
}

TEST_CASE("the selection can be looped, and cancelled with Esc while it is drawn") {
    Rig r;
    r.open();
    r.drag(r.at(2 * kBar), r.at(3 * kBar));
    CHECK(r.key("p"));
    CHECK(r.song().loop.start == 2 * kBar);
    CHECK(r.song().loop.end == 3 * kBar);
    r.press(r.at(4 * kBar));
    r.move(r.at(4 * kBar + kTicksPerBeat));
    CHECK(r.key("esc"));
    r.release();
    r.run(0.4);
    CHECK(r.isShown("audio.part.loop"));                    // the one from before
}

TEST_CASE("speed, direction and pitch are set beside the wave") {
    Rig r;
    r.open();
    r.click("audio.reverse");
    CHECK(r.audio().reversed);
    CHECK(r.audio().offsetSeconds == Approx(8.0));
    r.click("audio.reverse");
    CHECK_FALSE(r.audio().reversed);
    const RectF mode = r.where("audio.stretch");
    r.click(gfx::Point{mode.right() - 20.0f, mode.cy()});
    CHECK(r.audio().stretch == StretchMode::stretch);
    CHECK(r.audio().bpm > 0.0);
    const double bpm = r.audio().bpm;
    r.click("audio.half");
    CHECK(r.audio().bpm == Approx(bpm / 2.0));
    r.click("audio.twice");
    CHECK(r.audio().bpm == Approx(bpm));
    r.click(gfx::Point{mode.x + 20.0f, mode.cy()});
    CHECK(r.audio().stretch == StretchMode::off);
    const RectF pitch = r.where("audio.pitch");
    r.drag({pitch.cx(), pitch.cy() - 6.0f}, {pitch.cx(), pitch.cy() - 46.0f});
    CHECK(r.audio().semitones >= 1.0);
    CHECK(r.audio().semitones == std::round(r.audio().semitones));
}

TEST_CASE("normalising puts the loudest peak where it belongs") {
    Rig r;
    r.open();
    REQUIRE(r.waitUntil([&] { return r.find("audio.normalise")->isEnabled(); }));
    r.click("audio.normalise");
    CHECK(r.audio().gainDb == Approx(5.4).margin(0.7));     // a decaying sine of 0.5
}

TEST_CASE("the clip is sliced where its sounds begin") {
    Rig r;
    r.open();
    CHECK_FALSE(r.find("audio.to_clips")->isEnabled());
    r.click("audio.slices");
    REQUIRE(r.waitUntil([&] { return r.find("audio.to_clips")->isEnabled(); }));
    r.settle();
    const auto before = r.undoSteps();
    SECTION("into clips") {
        r.click("audio.to_clips");
        CHECK(r.song().tracks[0]->clips.size() >= 7);
        CHECK(r.undoSteps() == before + 1);
        REQUIRE(r.doc().undo());
        CHECK(r.song().tracks[0]->clips.size() == 1);
    }
    SECTION("into a sampler") {
        r.click("audio.to_sampler");
        REQUIRE(r.song().tracks.size() == 2);
        CHECK(r.song().tracks[1]->devices[0]->type == "sampler");
        CHECK(r.undoSteps() == before + 1);
    }
    SECTION("where the user says") {
        r.click(r.at(kBar + kTicksPerBeat / 2), 0, 2);      // between two hits
        r.click("audio.to_clips");
        const auto& clips = r.song().tracks[0]->clips;
        CHECK(std::any_of(clips.begin(), clips.end(), [](const auto& c) { return std::abs(c->start - kBar - kTicksPerBeat / 2) < 30; }));
    }
}

TEST_CASE("the clip can be heard alone") {
    Rig r;
    r.open();
    const RectF button = r.where("audio.listen");
    r.input.click(button.cx(), button.cy());                // no settle(): it moves as long as it plays
    CHECK(r.waitUntil([&] { return r.session->engine().isPreviewing(); }));
    r.input.click(button.cx(), button.cy());
    r.settle();
    CHECK_FALSE(r.session->engine().isPreviewing());
}

TEST_CASE("keys of the audio editor") {
    Rig r;
    r.open();
    r.panel->grabKeyboardFocus();
    const float wide = r.xOf(2 * kBar) - r.xOf(kBar);
    CHECK(r.key("shift+f"));
    r.drag(r.at(2 * kBar), r.at(3 * kBar));
    CHECK(r.key("z"));
    CHECK(r.xOf(2 * kBar) - r.xOf(kBar) > 2.0f * wide);
    CHECK(r.key("z"));
    CHECK(r.xOf(2 * kBar) - r.xOf(kBar) == Approx(wide).margin(1.0));
    r.session->engine().setPosition(2 * kBar);
    r.session->engine().pump(64);
    r.key("ctrl+shift+a");
    CHECK(r.key("right"));
    r.session->engine().pump(64);
    CHECK(r.session->engine().transport().tick > 2.0 * kBar);
}

TEST_CASE("empty states, menus and every size") {
    Rig r;
    CHECK(r.isShown("audio.empty"));
    CHECK_FALSE(r.key("right"));
    const ClipId id = r.open();
    CHECK_FALSE(r.isShown("audio.empty"));
    r.click(r.at(2 * kBar), kRight);
    const auto items = r.menu();
    CHECK(items.size() > 8);
    for (const auto& i : items) {
        INFO(i.text);
        CHECK((i.separator || !i.enabled || i.action || !i.submenu.empty()));
    }
    r.choose("Split here");
    CHECK(r.song().tracks[0]->clips.size() == 2);
    for (const bool chinese : {true, false})
        for (const auto [w, h] : {std::pair{2400, 900}, std::pair{500, 200}, std::pair{200, 100}, std::pair{40, 30}, std::pair{1100, 420}}) {
            r.ui.chinese = chinese;
            r.panel->setBounds(0, 0, w, h);
            r.run(0.1);
        }
    // Deleted while it is being dragged.
    const float y = r.at(kBar).y;
    r.press({r.xOf(kBar) + 2.0f, y});
    r.move({r.xOf(kBar) + 40.0f, y});
    REQUIRE(r.session->run("clip_remove", {{"clip", id.str()}}));
    r.move({r.xOf(kBar) + 60.0f, y});
    r.release();
    r.settle();
    CHECK(r.song().findClip(id) == nullptr);
    CHECK_FALSE(r.doc().inGroup());
}

TEST_CASE("a missing file is no reason to give up") {
    Rig r;
    r.open();
    REQUIRE(r.doc().edit(EditInfo("Test"), [](Project& p) -> Result<void> {
        p.media[0].file = "gone.wav";
        return {};
    }));
    r.run(0.3);
    r.waitUntil([n = 0]() mutable { return ++n > 100; });
    CHECK_FALSE(r.find("audio.normalise")->isEnabled());
    const float y = r.at(kBar).y;
    r.drag({r.xOf(5 * kBar) - 2.0f, y}, {r.xOf(3 * kBar) - 2.0f, y});
    CHECK(r.clip().end() == 3 * kBar);
}

TEST_CASE("the panel can be closed in the middle of everything") {
    Rig r;
    r.open();
    const RectF button = r.where("audio.listen");
    r.input.click(button.cx(), button.cy());
    const float y = r.at(kBar).y;
    r.press({r.xOf(kBar) + 2.0f, y});
    r.move({r.xOf(kBar) + 40.0f, y});
    r.panel.reset();
    r.waitUntil([n = 0]() mutable { return ++n > 60; });
    CHECK_FALSE(r.doc().inGroup());
}

TEST_CASE("the waveform menu can align a transient to the playhead and loop without copies") {
    Rig r;
    r.open();
    const auto before = r.undoSteps();
    r.session->engine().setPosition(2 * kBar + kTicksPerBeat);
    r.session->engine().pump(128);
    const auto where = r.at(2 * kBar);
    r.click(where, kRight);
    r.choose("Move this point to playhead");
    REQUIRE(r.audio().warp.size() == 2);
    CHECK(r.audio().warp.front().at == kBar + kTicksPerBeat);
    CHECK(r.audio().warp.front().source == kBar);
    CHECK(r.at(2 * kBar + kTicksPerBeat).x == Approx(where.x).margin(0.1));
    CHECK(r.undoSteps() == before + 1);
    r.click(where, kRight);
    r.choose("Reset timing");
    CHECK(r.audio().warp.empty());
    r.click(where, kRight);
    r.choose("Loop audio");
    CHECK(r.clip().loop);
    CHECK(r.clip().loopLength == 4 * kBar);
    CHECK(r.song().tracks.front()->clips.size() == 1);
    CHECK(r.undoSteps() == before + 3);
}

TEST_CASE("audio join from the editor keyboard keeps original sources for undo") {
    Rig r;
    const ClipId id = r.open();
    const MediaId original = r.audio().media;
    r.command("clip_split", {{"clip", id.str()}, {"at", "4:1"}});
    r.settle();
    REQUIRE(r.editor().clips.size() == 2);
    r.panel->takeFocus();
    const auto before = r.undoSteps();
    REQUIRE(r.key("ctrl+j"));
    REQUIRE(r.waitUntil([&] { return r.song().tracks.front()->clips.size() == 1; }));
    CHECK(r.clip().id == id);
    CHECK(r.audio().media != original);
    CHECK(r.undoSteps() == before + 1);
    REQUIRE(r.doc().undo());
    CHECK(r.song().tracks.front()->clips.size() == 2);
    CHECK(r.audio().media == original);
}
