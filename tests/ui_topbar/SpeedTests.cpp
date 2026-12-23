// The bar in a large song: what a frame costs, and that nothing is allocated for it where that depends on us.
#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/Patience.h"
#include "Rig.h"
#include "support/NoAlloc.h"

#include "ui/song/DragItems.h"

#include <algorithm>
#include <utility>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// 100 tracks, 2,000 clips, 50,000 notes, some of the tracks muted, tempo changes on the way.
void fill(Rig& r) {
    REQUIRE(r.doc().edit(EditInfo("Large song", Actor::user()), [](Project& p) -> Result<void> {
        constexpr Tick bar = kTicksPerBeat * 4;
        for (int t = 0; t < 100; ++t) {
            Track track;
            track.id = p.makeId<TrackId>();
            track.name = "Track " + std::to_string(t + 1);
            track.color = t % 16;
            track.mute = t % 10 == 3;
            for (int i = 0; i < 20; ++i) {
                Clip c;
                c.id = p.makeId<ClipId>();
                c.name = track.name;
                c.start = i * 4 * bar;
                c.length = 4 * bar;
                for (int n = 0; n < 25; ++n) {
                    Note note;
                    note.id = p.makeId<NoteId>();
                    note.start = n * kTicksPerBeat / 2;
                    note.pitch = static_cast<std::uint8_t>(40 + (n * 5 + t) % 40);
                    c.midi.edit().notes.push_back(note);
                }
                track.clips.emplace_back(std::move(c));
            }
            p.tracks.emplace_back(std::move(track));
        }
        for (int i = 1; i < 20; ++i) p.tempo.push_back({i * 4 * bar, 120.0 + i});
        return {};
    }));
}

// The smallest of many measurements: the machine may be busy with other things.
double fastest(Rig& r, int frames, const std::function<void(int)>& before = {}) {
    double best = 1000.0;
    for (int i = 0; i < frames; ++i) {
        if (before) before(i);
        r.frame(1.0 / 60.0, true);
        best = std::min(best, r.frameMs());
    }
    return best;
}

}  // namespace

TEST_CASE("a frame of the bar in a large song stays far below the budget") {
    const double kBudget = 1.5 * bitlody::testing::slowness();                         // milliseconds
    Rig r;
    fill(r);
    REQUIRE(r.song().tracks.size() == 100);
    r.frames(5);

    const double still = fastest(r, 60);
    // Playing: the playhead moves, the meters dance.
    float level = 0.0f;
    r.bar->soundSource().level = [&level] { level = level > 1.0f ? 0.1f : level + 0.013f; return MeterReading{level, level * 0.9f, level * 0.3f, level * 0.3f}; };
    const double playing = fastest(r, 60, [&](int i) { r.engine().setPosition(i * kTicksPerBeat); });
    r.hover("display.tempo");
    const double hovering = fastest(r, 60, [&](int i) { r.engine().setPosition(i * kTicksPerBeat); });
    // Dragging the tempo changes the song with every frame.
    const RectF at = r.where("display.tempo");
    r.input->press(at.x + 14.0f, at.y + 14.0f);
    const double dragging = fastest(r, 60, [&](int i) { r.input->drag(at.x + 14.0f, at.y + 14.0f - 4.0f * static_cast<float>(i + 1)); });
    r.input->release(at.x + 14.0f, at.y + 14.0f - 240.0f);
    r.click("topbar.history");
    r.frames(20);
    const double history = fastest(r, 30);
    WARN("ms per frame: still " << still << ", playing " << playing << ", hovering " << hovering << ", dragging the tempo " << dragging << ", history open " << history);
    CHECK(still < kBudget);
    CHECK(playing < kBudget);
    CHECK(hovering < kBudget);
    CHECK(dragging < kBudget);
    CHECK(history < kBudget);
}

TEST_CASE("playing allocates nothing in the parts that belong to the bar") {
    Rig r;
    fill(r);
    float level = 0.4f;
    r.bar->soundSource().level = [&level] { return MeterReading{level, level, level * 0.3f, level * 0.3f}; };
    for (int i = 0; i < 30; ++i) {
        r.engine().setPosition(i * 7 * kTicks16th);
        r.frames(1);
    }
    // Advancing everything...
    int count = 0;
    for (int i = 0; i < 60; ++i) {
        r.engine().setPosition(i * 5 * kTicks16th);
        r.ui.now += 1.0 / 60.0;
        const NoAllocScope guard;
        tickTree(*r.bar, 1.0 / 60.0);
        count += guard.count();
    }
    CHECK(count == 0);
    // ...and drawing the values, which change with every frame.
    gfx::DrawList list;
    count = 0;
    for (int i = 0; i < 120; ++i) {
        r.engine().setPosition(i % 60 * 5 * kTicks16th);
        r.bar->tick(1.0 / 60.0);
        list.reset(1720, 56, 1.0f, r.ui.theme->window);
        gfx::Canvas canvas(list, r.ui.gfx);
        for (const char* id : {"display.position", "display.time", "display.tempo", "display.meter", "display.key"}) {
            View* const view = r.find(id);
            const NoAllocScope guard;
            view->draw(canvas);
            if (i >= 60) count += guard.count();            // the first round needs new glyphs and room in the lists
        }
    }
    CHECK(count == 0);
}
