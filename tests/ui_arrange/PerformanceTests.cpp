// A frame of the arrangement with a large song: 100 tracks, 2,000 clips and 50,000 notes. It has to be cheap at every
// zoom, while playing, and while something is dragged. Allowed are 1.5 ms per frame; the smallest of many
// measurements counts, because the machine does other things as well.
#include "Rig.h"
#include "support/Patience.h"
#include "ui/Frame.h"

#include <algorithm>
#include <chrono>
#include <iostream>

using namespace arrange_test;

namespace {

Project largeSong() {
    Project p;
    std::vector<TrackId> tracks;
    TrackId group;
    for (int i = 0; i < 100; ++i) {
        edit::NewTrack t;
        t.type = i % 10 == 0 ? TrackType::group : TrackType::instrument;
        t.name = (i % 10 == 0 ? "Group " : "Track ") + std::to_string(i);
        t.parent = i % 10 == 0 ? TrackId() : group;
        const TrackId id = *edit::addTrack(p, t);
        if (i % 10 == 0) group = id;
        else tracks.push_back(id);
    }
    int clips = 0;
    for (int bar = 0; clips < 2000; bar += 4)
        for (std::size_t t = 0; t < tracks.size() && clips < 2000; ++t, ++clips) {
            const ClipId id = *edit::addMidiClip(p, tracks[t], bar * kBar, 4 * kBar, "Clip " + std::to_string(clips));
            (void) edit::editNotes(p, id, [&](MidiContent& c) -> Result<void> {
                for (int n = 0; n < 25; ++n) {
                    Note note;
                    note.start = n * kBar * 4 / 25;
                    note.length = kTicksPerBeat / 2;
                    note.pitch = 48 + (n * 7 + static_cast<int>(t)) % 30;
                    c.notes.push_back(note);
                }
                return {};
            });
        }
    // Automation on some tracks, and a loop
    for (std::size_t t = 0; t < tracks.size(); t += 9) {
        const LaneId lane = *edit::ensureLane(p, tracks[t], ParamRef{{}, "volume"});
        for (int i = 0; i < 200; ++i) p.editLane(lane)->points.push_back({i * kBar / 2, -12.0 + 10.0 * std::sin(i * 0.3), 0.0, false});
        p.editLane(lane)->visible = true;
    }
    p.loop = {true, 8 * kBar, 16 * kBar};
    return p;
}

struct Times { double best = 1.0e9, middle = 0.0; std::size_t quads = 0; };

// Frames as the window makes them: tick, then draw into the list for the graphics card.
template <class Before>
Times measure(Rig& r, Before&& before) {
    gfx::DrawList list;
    FrameMaker maker(r.ui, r.root);
    std::vector<double> all;
    double now = r.ui.now;
    for (int i = 0; i < 120; ++i) {
        before(i);
        now += 1.0 / 60.0;
        const auto start = std::chrono::steady_clock::now();
        maker.make(now, 3440, 1800, 2.0f, list, true);
        all.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    std::sort(all.begin(), all.end());
    return {all.front(), all[all.size() / 2], list.quads.size()};
}

}  // namespace

TEST_CASE("a frame with a large song stays below 1.5 ms", "[performance]") {
    Rig r(1720, 900);
    r.doc().load(largeSong());
    r.frames(20);
    REQUIRE(r.song().tracks.size() == 100);
    const auto report = [](const char* what, const Times& t) {
        std::cout << "arrangement, " << what << ": best " << t.best << " ms, median " << t.middle << " ms, " << t.quads << " quads\n";
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__)
        CHECK(t.best < 1.5 * bitlody::testing::slowness());
#endif
    };
    report("at rest", measure(r, [](int) {}));

    REQUIRE(r.shortcut("view.zoom_all"));
    r.frames(60);
    report("the whole song", measure(r, [](int) {}));
    report("small tracks, scrolling", [&] {
        for (int i = 0; i < 6; ++i) (void) r.shortcut("view.zoom_out_vertical");
        r.frames(60);
        return measure(r, [&](int i) { r.input.wheel(900, 500, 0.0f, i % 40 < 20 ? -1.0f : 1.0f); });
    }());
    r.ui.engine().playFrom(0);
    report("playing", measure(r, [&](int) { r.ui.engine().pump(735); }));
    r.ui.engine().stop();

    // A clip on its way: every movement of the mouse is an edit of the song.
    for (int i = 0; i < 6; ++i) (void) r.shortcut("view.zoom_in_vertical");
    r.input.wheel(900, 500, 0.0f, 500.0f);      // back to the first track
    r.frames(120);
    TrackId first;
    for (const auto& t : r.song().tracks)
        if (t->type == TrackType::instrument && !first) first = t->id;
    const float y = r.y(first, 0.7f), x = r.x(2 * kBar);
    const auto stepBefore = r.steps();
    const Tick placeBefore = r.song().findTrack(first)->clips.front()->start;
    r.input.press(x, y);
    report("dragging a clip", measure(r, [&](int i) { r.input.drag(x + 4.0f + static_cast<float>(i % 50) * 5.0f, y); }));
    CHECK(r.song().findTrack(first)->clips.front()->start != placeBefore);     // it really was on its way
    r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
    CHECK(r.song().findTrack(first)->clips.front()->start == placeBefore);
    CHECK(r.steps() == stepBefore);
}
