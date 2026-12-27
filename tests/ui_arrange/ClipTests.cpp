// Everything the mouse does with clips in the arrangement.
#include "Rig.h"

using namespace arrange_test;

TEST_CASE("a press selects, a drag moves with the grid, and it is one step for undo") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, kBar), b = r.notes(r.bass, 0, kBar);
    const auto steps = r.steps();
    const float x = r.x(kBar + kBar / 2), y = r.y(r.lead, 0.7f);
    r.input.press(x, y);
    CHECK(r.editor().isSelected(a));                    // before anything moves
    CHECK(r.editor().track == r.lead);
    const float beat = r.x(kTicksPerBeat) - r.x(0);
    r.input.drag(x + beat * 2.2f, y);
    r.frames();
    CHECK(r.clip(a).start == kBar + 2 * kTicksPerBeat); // to the nearest line, and at once
    r.input.drag(x + beat * 4.1f, y);
    r.input.release(x + beat * 4.1f, y);
    CHECK(r.clip(a).start == 2 * kBar);
    CHECK(r.clip(b).start == 0);
    CHECK(r.steps() == steps + 1);
    REQUIRE(r.doc().undo());
    CHECK(r.clip(a).start == kBar);
}

TEST_CASE("less than three units are a click and change nothing") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, kBar);
    const auto steps = r.steps();
    r.drag(r.x(kBar + kBar / 2), r.y(r.lead, 0.7f), r.x(kBar + kBar / 2) + 2.0f, r.y(r.lead, 0.7f));
    CHECK(r.clip(a).start == kBar);
    CHECK(r.steps() == steps);
}

TEST_CASE("Shift turns snapping around, Ctrl locks one direction, Esc takes everything back") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, kBar);
    const float x = r.x(kBar + kBar / 2), y = r.y(r.lead, 0.7f), beat = r.x(kTicksPerBeat) - r.x(0);
    r.input.press(x, y);
    r.input.drag(x + beat * 1.3f, y);
    CHECK(r.clip(a).start == kBar + kTicksPerBeat);
    r.input.drag(x + beat * 1.3f, y, kShift);
    CHECK(r.clip(a).start != kBar + kTicksPerBeat);
    CHECK(static_cast<double>(r.clip(a).start) == Approx(static_cast<double>(kBar) + 1.3 * kTicksPerBeat).margin(kTicksPerBeat * 0.03));
    // Far to the side and a little down: with Ctrl it stays on its track.
    r.input.drag(x + beat * 4.0f, r.y(r.bass), kMod);
    CHECK(r.song().findTrack(r.lead)->clips.size() == 1);
    r.input.drag(x + beat * 4.0f, r.y(r.bass));
    CHECK(r.song().findTrack(r.bass)->clips.size() == 1);
    const auto steps = r.steps();
    CHECK(r.input.key(juce::KeyPress(juce::KeyPress::escapeKey)));
    r.frames(20);
    CHECK(r.clip(a).start == kBar);
    CHECK(r.song().findTrack(r.lead)->clips.size() == 1);
    CHECK(r.steps() == steps);
    // What the mouse does until it is let go means nothing any more.
    r.input.drag(x + beat * 8.0f, y);
    r.input.release(x + beat * 8.0f, y);
    CHECK(r.clip(a).start == kBar);
    CHECK_FALSE(r.doc().inGroup());
}

TEST_CASE("notes do not go on tracks for sound") {
    Rig r;
    const ClipId a = r.notes(r.bass, kBar, kBar);
    r.drag(r.x(kBar + kBar / 2), r.y(r.bass, 0.7f), r.x(kBar + kBar / 2), r.y(r.voice, 0.7f));
    CHECK(r.track(r.voice).clips.empty());
    CHECK(r.clip(a).start == kBar);
    CHECK(r.track(r.bass).clips.size() == 1);
}

TEST_CASE("a clip that is dragged over others cuts only what lies under it at the end") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, kBar), b = r.notes(r.lead, 2 * kBar, kBar), c = r.notes(r.lead, 4 * kBar, 2 * kBar);
    // Across b, and with its end into c.
    r.drag(r.x(kBar / 2), r.y(r.lead, 0.7f), r.x(kBar / 2 + 3 * kBar + kBar / 2), r.y(r.lead, 0.7f));
    CHECK(r.clip(a).start == 3 * kBar + kBar / 2);
    CHECK(r.clip(b).start == 2 * kBar);
    CHECK(r.clip(b).length == kBar);
    CHECK(r.clip(c).start == 4 * kBar + kBar / 2);
    CHECK(r.clip(c).length == kBar + kBar / 2);
}

TEST_CASE("several selected clips move together, and one alone stays selected after a click") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, kBar), b = r.notes(r.bass, 2 * kBar, kBar);
    r.click(r.x(kBar + kBar / 2), r.y(r.lead, 0.7f));
    r.click(r.x(2 * kBar + kBar / 2), r.y(r.bass, 0.7f), kMod);
    CHECK(r.editor().clips.size() == 2);
    r.drag(r.x(kBar + kBar / 2), r.y(r.lead, 0.7f), r.x(kBar + kBar / 2 + kBar), r.y(r.lead, 0.7f));
    CHECK(r.clip(a).start == 2 * kBar);
    CHECK(r.clip(b).start == 3 * kBar);
    CHECK(r.editor().clips.size() == 2);
    r.click(r.x(2 * kBar + kBar / 2), r.y(r.lead, 0.7f));
    CHECK(r.editor().clips == std::vector<ClipId>{a});
    // At the beginning of the song all of them stop.
    r.click(r.x(3 * kBar + kBar / 2), r.y(r.bass, 0.7f), kMod);
    r.drag(r.x(3 * kBar + kBar / 2), r.y(r.bass, 0.7f), r.x(0) + 2.0f, r.y(r.bass, 0.7f));
    CHECK(r.clip(a).start == 0);
    CHECK(r.clip(b).start == kBar);
}

TEST_CASE("Alt copies, Alt and Shift make a linked copy") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, kBar);
    const auto steps = r.steps();
    r.drag(r.x(kBar / 2), r.y(r.lead, 0.7f), r.x(kBar / 2 + 2 * kBar), r.y(r.lead, 0.7f), kAlt);
    REQUIRE(r.track(r.lead).clips.size() == 2);
    CHECK(r.clip(a).start == 0);
    CHECK(r.track(r.lead).clips[1]->start == 2 * kBar);
    CHECK(r.clip(a).linkGroup == 0);
    CHECK(r.steps() == steps + 1);
    CHECK(r.editor().isSelected(r.track(r.lead).clips[1]->id));

    r.drag(r.x(kBar / 2), r.y(r.lead, 0.7f), r.x(kBar / 2 + 4 * kBar), r.y(r.lead, 0.7f), both(kAlt, kShift));
    REQUIRE(r.track(r.lead).clips.size() == 3);
    CHECK(r.clip(a).linkGroup != 0);
    CHECK(r.track(r.lead).clips[2]->linkGroup == r.clip(a).linkGroup);
}

TEST_CASE("pressing and releasing Alt during a drag switches between moving and copying") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, kBar);
    const float x = r.x(kBar / 2), y = r.y(r.lead, 0.7f), bar = r.x(kBar) - r.x(0);
    r.input.press(x, y);
    r.input.drag(x + bar * 2.0f, y);
    CHECK(r.track(r.lead).clips.size() == 1);
    r.input.drag(x + bar * 2.0f, y, kAlt);
    CHECK(r.track(r.lead).clips.size() == 2);
    r.input.drag(x + bar * 2.0f, y);
    CHECK(r.track(r.lead).clips.size() == 1);
    r.input.release(x + bar * 2.0f, y);
    CHECK(r.clip(a).start == 2 * kBar);
}

TEST_CASE("the edges change the length, the content stays where it is") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, 2 * kBar);
    r.drag(r.x(3 * kBar) - 2.0f, r.y(r.lead, 0.4f), r.x(2 * kBar), r.y(r.lead, 0.4f));
    CHECK(r.clip(a).start == kBar);
    CHECK(r.clip(a).length == kBar);
    r.drag(r.x(kBar) + 2.0f, r.y(r.lead, 0.4f), r.x(kBar + kTicksPerBeat), r.y(r.lead, 0.4f));
    CHECK(r.clip(a).start == kBar + kTicksPerBeat);
    CHECK(r.clip(a).end() == 2 * kBar);
    CHECK(r.clip(a).offset == kTicksPerBeat);
    // It never gets shorter than a grid step.
    r.drag(r.x(2 * kBar) - 2.0f, r.y(r.lead, 0.4f), r.x(0), r.y(r.lead, 0.4f));
    CHECK(r.clip(a).length == kTicksPerBeat);
}

TEST_CASE("the lower right corner repeats a clip") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, kBar);
    r.drag(r.x(kBar) - 2.0f, r.y(r.lead, 0.88f), r.x(3 * kBar), r.y(r.lead, 0.88f));
    CHECK(r.clip(a).loop);
    CHECK(r.clip(a).loopLength == kBar);
    CHECK(r.clip(a).length == 3 * kBar);
}

TEST_CASE("Alt and a click cut a clip, and so do the scissors") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, 4 * kBar);
    r.click(r.x(kBar), r.y(r.lead, 0.7f), kAlt);
    REQUIRE(r.track(r.lead).clips.size() == 2);
    CHECK(r.clip(a).length == kBar);
    REQUIRE(r.shortcut("tool.split"));
    r.click(r.x(2 * kBar), r.y(r.lead, 0.7f));
    CHECK(r.track(r.lead).clips.size() == 3);
    REQUIRE(r.doc().undo());
    CHECK(r.track(r.lead).clips.size() == 2);
}

TEST_CASE("the eraser and the mute tool work on everything they are wiped over, in one step") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, kBar), b = r.notes(r.lead, 2 * kBar, kBar), c = r.notes(r.lead, 5 * kBar, kBar);
    auto steps = r.steps();
    REQUIRE(r.shortcut("tool.mute"));
    r.drag(r.x(kBar / 2), r.y(r.lead, 0.7f), r.x(3 * kBar), r.y(r.lead, 0.7f), {}, 24);
    CHECK(r.clip(a).muted);
    CHECK(r.clip(b).muted);
    CHECK_FALSE(r.clip(c).muted);
    CHECK(r.steps() == steps + 1);
    REQUIRE(r.shortcut("tool.erase"));
    steps = r.steps();
    r.drag(r.x(kBar / 2), r.y(r.lead, 0.7f), r.x(3 * kBar), r.y(r.lead, 0.7f), {}, 24);
    CHECK_FALSE(r.has(a));
    CHECK_FALSE(r.has(b));
    CHECK(r.has(c));
    CHECK(r.steps() == steps + 1);
}

TEST_CASE("the pencil draws a clip of the length it is pulled to") {
    Rig r;
    REQUIRE(r.shortcut("tool.draw"));
    r.drag(r.x(kBar) + 2.0f, r.y(r.lead), r.x(3 * kBar) - 2.0f, r.y(r.lead));
    REQUIRE(r.track(r.lead).clips.size() == 1);
    CHECK(r.track(r.lead).clips[0]->start == kBar);
    CHECK(r.track(r.lead).clips[0]->length == 2 * kBar);
    // Sound cannot be drawn.
    r.drag(r.x(kBar), r.y(r.voice), r.x(3 * kBar), r.y(r.voice));
    CHECK(r.track(r.voice).clips.empty());
}

TEST_CASE("a rubber band selects what it touches; Shift adds, Ctrl turns around") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, kBar), b = r.notes(r.bass, 2 * kBar, kBar), c = r.notes(r.bass, 6 * kBar, kBar);
    r.drag(r.x(kBar / 2), r.y(r.lead, 0.9f), r.x(2 * kBar + kBar / 2), r.y(r.bass, 0.5f));
    CHECK(r.editor().isSelected(a));
    CHECK(r.editor().isSelected(b));
    CHECK_FALSE(r.editor().isSelected(c));
    r.drag(r.x(5 * kBar), r.y(r.bass, 0.2f), r.x(6 * kBar + kBar / 2), r.y(r.bass, 0.8f), kShift);
    CHECK(r.editor().clips.size() == 3);
    r.drag(r.x(kBar / 2), r.y(r.lead, 0.2f), r.x(kBar + kBar / 2), r.y(r.lead, 0.8f), kMod);
    CHECK(r.editor().clips.size() == 2);
    CHECK_FALSE(r.editor().isSelected(a));
    // A click on an empty place selects nothing but the track.
    r.click(r.x(9 * kBar), r.y(r.lead));
    CHECK(r.editor().clips.empty());
    CHECK(r.editor().track == r.lead);
}

TEST_CASE("a double click opens a clip, or makes one of a bar where there is none") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, kBar);
    r.editor().dock = DockTab::none;
    r.doubleClick(r.x(kBar / 2), r.y(r.lead, 0.7f));
    CHECK(r.editor().dock == DockTab::pianoRoll);
    CHECK(r.editor().clip == a);
    r.editor().dock = DockTab::none;
    r.doubleClick(r.x(5 * kBar + kBar / 3), r.y(r.bass));
    REQUIRE(r.track(r.bass).clips.size() == 1);
    CHECK(r.track(r.bass).clips[0]->start == 5 * kBar);
    CHECK(r.track(r.bass).clips[0]->length == kBar);
    CHECK(r.editor().clip == r.track(r.bass).clips[0]->id);
    CHECK(r.editor().dock == DockTab::pianoRoll);
    const ClipId sound = r.sound(0, 2 * kBar);
    r.doubleClick(r.x(kBar), r.y(r.voice, 0.6f));
    CHECK(r.editor().dock == DockTab::audioClip);
    CHECK(r.editor().clip == sound);
}

TEST_CASE("opening a selected MIDI clip keeps the other parts and targets the right track") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, kBar), b = r.notes(r.bass, kBar, kBar);
    const auto steps = r.steps();
    const float x = r.x(kBar / 2), y = r.y(r.lead, 0.7f);
    r.editor().dock = DockTab::none;
    r.click(x, y);
    r.editor().notes = {r.clip(a).midi->notes.front().id};
    r.click(r.x(kBar + kBar / 2), r.y(r.bass, 0.7f), kMod);
    REQUIRE(r.editor().clips == std::vector<ClipId>{a, b});
    REQUIRE(r.editor().clip == b);
    CHECK(r.editor().notes.empty());
    r.editor().notes = {r.clip(b).midi->notes.front().id};

    SECTION("double click") {
        r.doubleClick(x, y);
    }
    SECTION("Open in the piano roll from the context menu") {
        r.click(x, y, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier));
        REQUIRE(r.ui.overlay->isOpenFor(r.view("arrange.timeline")));
        REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::homeKey)));
        REQUIRE(r.input.key(juce::KeyPress(juce::KeyPress::returnKey)));
    }
    CHECK(r.editor().dock == DockTab::pianoRoll);
    CHECK(r.editor().clips == std::vector<ClipId>{a, b});
    CHECK(r.editor().clip == a);
    CHECK(r.editor().track == r.lead);
    CHECK(r.editor().notes.empty());
    CHECK(r.steps() == steps);
}

TEST_CASE("Enter opens several MIDI parts in the piano roll and a single part in the previous editor") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, kBar), b = r.notes(r.bass, 2 * kBar, kBar);
    r.editor().dock = DockTab::stepGrid;
    r.frames();
    r.editor().dock = DockTab::none;
    SECTION("one part") {
        r.click(r.x(kBar + kBar / 2), r.y(r.lead, 0.7f));
        REQUIRE(r.shortcut("clip.open"));
        CHECK(r.editor().dock == DockTab::stepGrid);
        CHECK(r.editor().clip == a);
    }
    SECTION("an audio clip does not count as a second MIDI part") {
        const ClipId voice = r.sound(0, kBar);
        r.click(r.x(kBar / 2), r.y(r.voice, 0.7f));
        r.click(r.x(kBar + kBar / 2), r.y(r.lead, 0.7f), kShift);
        REQUIRE(r.shortcut("clip.open"));
        CHECK(r.editor().clips == std::vector<ClipId>{voice, a});
        CHECK(r.editor().dock == DockTab::stepGrid);
    }
    SECTION("rubber band") {
        r.drag(r.x(kBar / 2), r.y(r.lead, 0.9f), r.x(2 * kBar + kBar / 2), r.y(r.bass));
        const auto current = r.editor().clip;
        REQUIRE(r.shortcut("clip.open"));
        CHECK(r.editor().dock == DockTab::pianoRoll);
        CHECK(r.editor().clips == std::vector<ClipId>{a, b});
        CHECK(r.editor().isSelected(current));
        CHECK(r.editor().clip == current);
    }
    SECTION("Select All with no current track or clip") {
        REQUIRE(r.shortcut("edit.select_all"));
        REQUIRE(r.shortcut("clip.open"));
        CHECK(r.editor().dock == DockTab::pianoRoll);
        CHECK(r.editor().clips == std::vector<ClipId>{a, b});
        CHECK(r.editor().track == r.lead);
        CHECK(r.editor().clip == a);
    }
}

TEST_CASE("a double click cannot reselect a MIDI part deleted between presses") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, kBar), b = r.notes(r.bass, kBar, kBar);
    const float x = r.x(kBar / 2), y = r.y(r.lead, 0.7f);
    r.click(x, y);
    r.click(r.x(kBar + kBar / 2), r.y(r.bass, 0.7f), kShift);
    REQUIRE(r.editor().clips.size() == 2);
    r.input.click(x, y);
    REQUIRE(r.editor().clips == std::vector<ClipId>{a});
    REQUIRE(r.session->run("clip_remove", {{"clip", b.str()}}));
    r.input.press(x, y, {}, 2);
    r.input.release(x, y);
    CHECK(r.editor().clip == a);
    CHECK(r.editor().clips == std::vector<ClipId>{a});
}

TEST_CASE("handles of sounds: fades and gain, with a double click back to nothing") {
    Rig r;
    REQUIRE(r.session->run("track_view", {{"track", r.voice.str()}, {"height", 90}}));
    const ClipId a = r.sound(kBar, 4 * kBar);
    r.frames(40);
    const RectF row = r.placeOf("arrange." + r.voice.str());
    r.input.move(r.x(3 * kBar), row.cy());
    r.frames(20);
    // The handles sit in the upper corners of the body and in the middle of its lower edge.
    float fadeY = 0.0f;
    for (float y = row.y + 4.0f; y < row.y + 40.0f && r.clip(a).audio.fadeIn == 0; y += 4.0f) {
        fadeY = y;
        r.drag(r.x(kBar) + 7.0f, y, r.x(2 * kBar) + 7.0f, y);
        if (r.clip(a).start != kBar) REQUIRE(r.doc().undo());      // that was the edge
    }
    CHECK(r.clip(a).audio.fadeIn == kBar);
    r.doubleClick(r.x(2 * kBar), fadeY);
    CHECK(r.clip(a).audio.fadeIn == 0);

    r.drag(r.x(3 * kBar), row.cy() + 10.0f, r.x(3 * kBar), row.cy() - 20.0f, both(kMod, kShift));
    CHECK(r.clip(a).audio.gainDb > 0.4);
    CHECK(r.clip(a).start == kBar);
    // Alt and the wheel, too; a plain wheel does not touch it.
    const double gain = r.clip(a).audio.gainDb;
    r.input.wheel(r.x(3 * kBar), row.cy(), 0.0f, -1.0f);
    CHECK(r.clip(a).audio.gainDb == gain);
    r.input.wheel(r.x(3 * kBar), row.cy(), 0.0f, -1.0f, kAlt);
    CHECK(r.clip(a).audio.gainDb < gain);
}

TEST_CASE("Ctrl and Alt slip the content inside of a clip") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, 2 * kBar);
    r.drag(r.x(kBar) - 1.0f + 6.0f, r.y(r.lead, 0.4f), r.x(kBar) + 5.0f, r.y(r.lead, 0.4f));          // nothing: a click
    r.drag(r.x(3 * kBar) - 2.0f, r.y(r.lead, 0.4f), r.x(2 * kBar), r.y(r.lead, 0.4f));
    REQUIRE(r.clip(a).length == kBar);
    const float x = r.x(kBar + kBar / 2);
    r.drag(x, r.y(r.lead, 0.7f), x - (r.x(kTicksPerBeat) - r.x(0)), r.y(r.lead, 0.7f), both(kMod, kAlt));
    CHECK(r.clip(a).start == kBar);
    CHECK(r.clip(a).length == kBar);
    CHECK(r.clip(a).offset == kTicksPerBeat);
}

TEST_CASE("arrow keys move clips over others without cutting them on the way") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, kTicksPerBeat), b = r.notes(r.lead, 2 * kTicksPerBeat, kTicksPerBeat);
    r.click(r.x(kTicksPerBeat / 2), r.y(r.lead, 0.7f));
    const auto steps = r.steps();
    for (int i = 0; i < 4; ++i) {
        REQUIRE(r.shortcut("edit.nudge_right"));
        if (i == 1) CHECK_FALSE(r.has(b));              // it lies on the other one
    }
    CHECK(r.clip(a).start == 4 * kTicksPerBeat);
    CHECK(r.clip(b).start == 2 * kTicksPerBeat);
    CHECK(r.clip(b).length == kTicksPerBeat);
    CHECK(r.steps() == steps + 1);
    // After a while it is another movement.
    r.frames(120);
    REQUIRE(r.shortcut("edit.nudge_left"));
    CHECK(r.clip(a).start == 3 * kTicksPerBeat);
    CHECK(r.steps() == steps + 2);
    REQUIRE(r.doc().undo());
    CHECK(r.clip(a).start == 4 * kTicksPerBeat);
    REQUIRE(r.doc().undo());
    CHECK(r.clip(a).start == 0);
}

TEST_CASE("splitting at the playhead takes the selected clips") {
    Rig r;
    const ClipId a = r.notes(r.lead, 0, 2 * kBar), b = r.notes(r.bass, 0, 2 * kBar);
    r.click(r.x(kBar / 2), r.y(r.lead, 0.7f));
    r.ui.engine().setPosition(kBar);
    r.frames(2);
    REQUIRE(r.shortcut("edit.split"));
    CHECK(r.track(r.lead).clips.size() == 2);
    CHECK(r.clip(a).length == kBar);
    CHECK(r.clip(b).length == 2 * kBar);
    CHECK(r.editor().clips.size() == 2);                // both halves can be moved on together
}

TEST_CASE("clips dragged below the last track get a track of their own") {
    Rig r;
    const ClipId a = r.notes(r.bass, kBar, kBar);
    const auto tracks = r.song().tracks.size();
    const RectF last = r.placeOf("arrange." + r.voice.str());
    r.drag(r.x(kBar + kBar / 2), r.y(r.bass, 0.7f), r.x(kBar + kBar / 2), last.bottom() + 60.0f);
    CHECK(r.song().tracks.size() == tracks + 1);
    const Track* owner = nullptr;
    REQUIRE(r.song().findClip(a, &owner) != nullptr);
    CHECK(owner->type == TrackType::instrument);
    CHECK(owner->id != r.bass);
    REQUIRE(r.doc().undo());
    CHECK(r.song().tracks.size() == tracks);
}

TEST_CASE("what an AI does during a drag is kept, also when the drag is taken back") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, kBar);
    const auto rename = [&](const char* name) {
        REQUIRE(r.doc().edit(EditInfo("Rename", Actor::ai("Helper")), [&](Project& p) -> Result<void> {
            p.editTrack(r.bass)->name = name;
            return {};
        }));
    };
    const float x = r.x(kBar + kBar / 2), y = r.y(r.lead, 0.7f), bar = r.x(kBar) - r.x(0);
    r.input.press(x, y);
    r.input.drag(x + bar, y);
    rename("Sub");
    r.input.drag(x + 2.0f * bar, y);
    r.input.release(x + 2.0f * bar, y);
    r.frames(5);
    CHECK(r.track(r.bass).name == "Sub");
    CHECK(r.clip(a).start == 3 * kBar);

    r.input.press(x + 2.0f * bar, y);
    r.input.drag(x, y);
    rename("Deep");
    r.input.drag(x - bar, y);
    CHECK(r.input.key(juce::KeyPress(juce::KeyPress::escapeKey)));
    r.input.release(x, y);
    CHECK(r.track(r.bass).name == "Deep");
    CHECK(r.clip(a).start == 3 * kBar);
}

TEST_CASE("a clip or its track may vanish while it is being dragged") {
    Rig r;
    const ClipId a = r.notes(r.lead, kBar, kBar);
    const float x = r.x(kBar + kBar / 2), y = r.y(r.lead, 0.7f), bar = r.x(kBar) - r.x(0);
    r.input.press(x, y);
    r.input.drag(x + bar, y);
    r.frames();
    REQUIRE(r.doc().edit(EditInfo("Delete", Actor::ai("Helper")), [&](Project& p) { return edit::removeTracks(p, {r.lead}); }));
    r.frames(2);
    r.input.drag(x + 2.0f * bar, y);
    r.frames(2);
    r.input.release(x + 2.0f * bar, y);
    r.frames(20);
    CHECK(r.song().findTrack(r.lead) == nullptr);
    CHECK_FALSE(r.has(a));
    CHECK_FALSE(r.doc().inGroup());
}

TEST_CASE("another song during a drag") {
    Rig r;
    (void) r.notes(r.lead, kBar, kBar);
    const float x = r.x(kBar + kBar / 2), y = r.y(r.lead, 0.7f);
    r.input.press(x, y);
    r.input.drag(x + 60.0f, y);
    r.doc().load(Project());
    r.frames(3);
    r.input.drag(x + 90.0f, y);
    r.input.release(x + 90.0f, y);
    r.frames(3);
    CHECK(r.song().tracks.empty());
    CHECK_FALSE(r.doc().inGroup());
}

TEST_CASE("repeating a recording from the lower corner makes a single audio loop") {
    Rig r;
    const ClipId a = r.sound(0, kBar);
    const auto steps = r.steps();
    r.drag(r.x(kBar) - 2.0f, r.y(r.voice, 0.88f), r.x(3 * kBar), r.y(r.voice, 0.88f));
    REQUIRE(r.track(r.voice).clips.size() == 1);
    CHECK(r.clip(a).loop);
    CHECK(r.clip(a).loopLength == kBar);
    CHECK(r.clip(a).length == 3 * kBar);
    CHECK(r.steps() == steps + 1);
    REQUIRE(r.doc().undo());
    CHECK_FALSE(r.clip(a).loop);
    CHECK(r.clip(a).length == kBar);
}
