// A large song must not make the step grid slow.
#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/Patience.h"
#include "support/NoAlloc.h"

#include "Rig.h"

#include "core/Edit.h"
#include "devices/chip/ChipInstruments.h"
#include "engine/Engine.h"

#include <algorithm>
#include <functional>
#include <iostream>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

#ifdef NDEBUG
const double kBudget = 1.5 * bitlody::testing::slowness();                  // milliseconds
#else
const double kBudget = 15.0 * bitlody::testing::slowness();                 // without optimisation, for finding what has become much slower
#endif

// 100 drum tracks, 2,000 clips and 50,000 notes. The clip on show has 128 steps and most of them are lit.
struct Large {
    Project song = Project::createEmpty();
    ClipId shown;
    std::size_t clips = 0, notes = 0;
};

Large largeSong() {
    Large out;
    Project& p = out.song;
    const DeviceSpec* drums = findDeviceSpec("drums");
    REQUIRE(drums != nullptr);
    for (int i = 0; i < 100; ++i) {
        const TrackId id = *edit::addTrack(p, edit::NewTrack{});
        REQUIRE(edit::addDevice(p, id, makeDevice(*drums), [](const Device&) { return edit::DeviceRole::instrument; }));
        Track* track = p.editTrack(id);
        for (int c = 0; c < 20; ++c) {
            const bool shown = i == 0 && c == 0;
            Clip clip;
            clip.id = p.makeId<ClipId>();
            clip.type = ClipType::midi;
            clip.name = "Pattern";
            clip.start = c * 8 * kBar;
            clip.length = shown ? 8 * kBar : 2 * kBar;
            const int count = shown ? 1200 : 25;
            for (int n = 0; n < count; ++n) {
                Note note;
                note.id = p.makeId<NoteId>();
                note.start = clip.length * n / count;
                note.length = kStep;
                note.pitch = static_cast<std::uint8_t>(drumPads()[static_cast<std::size_t>(n * 7 % kDrumPads)].note);
                note.velocity = static_cast<std::uint8_t>(30 + n * 13 % 90);
                clip.midi.edit().notes.push_back(note);
            }
            out.notes += static_cast<std::size_t>(count);
            ++out.clips;
            if (shown) out.shown = clip.id;
            track->clips.push_back(std::move(clip));
        }
    }
    return out;
}

struct Timing { double best, median; };

Timing timeOf(Rig& r, int frames, const std::function<void(int)>& before) {
    std::vector<double> ms;
    for (int i = 0; i < frames; ++i) {
        before(i);
        r.ui.requestFrame();
        r.frame();
        ms.push_back(r.frames.lastMs());
    }
    std::sort(ms.begin(), ms.end());
    return {ms.front(), ms[ms.size() / 2]};
}

double milliseconds(const std::function<void()>& work) {
    double best = 1.0e9;
    for (int i = 0; i < 12; ++i) {
        const double start = juce::Time::getMillisecondCounterHiRes();
        work();
        best = std::min(best, juce::Time::getMillisecondCounterHiRes() - start);
    }
    return best;
}

}  // namespace

TEST_CASE("a frame of the step grid with a large song stays within its budget", "[speed]") {
    Rig r(1400, 720);
    const Large large = largeSong();
    r.doc().load(large.song);
    REQUIRE(r.song().tracks.size() == 100);
    REQUIRE(large.clips == 2000);
    REQUIRE(large.notes >= 50000);
    r.show(large.shown);

    const Timing still = timeOf(r, 120, [](int) {});
    const auto p = r.at(0, 0);
    r.press(p);
    const Timing painting = timeOf(r, 120, [&](int i) {
        const auto to = r.at(0, i % 40);
        r.input.drag(to.x, to.y);
    });
    r.release();
    r.session->engine().playFrom(0);
    double tick = 0.0;
    const Timing playing = timeOf(r, 120, [&](int) {
        tick = r.session->engine().transport().tick;
        r.session->engine().pump(512);
    });
    r.session->engine().stop();
    std::cout << "step grid with 100 tracks, " << large.clips << " clips, " << large.notes << " notes, best/median in ms: still " << still.best << "/" << still.median << ", painting " << painting.best << "/" << painting.median << ", playing " << playing.best << "/" << playing.median << "\n";
    CHECK(tick > 0.0);
    CHECK(still.best < kBudget);
    CHECK(painting.best < kBudget);
    CHECK(playing.best < kBudget);
}

TEST_CASE("the step grid reacts quickly to a change of a large song", "[speed]") {
    Rig r(1400, 720);
    const Large large = largeSong();
    r.doc().load(large.song);
    r.show(large.shown);
    int n = 0;
    const auto change = [&] {
        REQUIRE(r.doc().edit(EditInfo("Louder", Actor::user(), "drag"), [&](Project& p) {
            return edit::editNotes(p, large.shown, [&](MidiContent& m) -> Result<void> {
                m.notes[3].velocity = static_cast<std::uint8_t>(20 + ++n % 90);
                return {};
            });
        }));
    };
    const double with = milliseconds(change);
    r.panel.reset();
    const double without = milliseconds(change);
    std::cout << "change of a note: " << without << " ms, with the step grid " << with << " ms\n";
    CHECK(with - without < 2.0 * kBudget);
}

// The canvas makes its own few stacks for every frame, whatever is drawn; a panel that made one text or list per row would
// be far above that.
TEST_CASE("frames in which only the playhead moves allocate next to nothing", "[speed]") {
    Rig r(1400, 720);
    const Large large = largeSong();
    r.doc().load(large.song);
    r.show(large.shown);
    r.run(0.5);
    int most = 0;
    for (int i = 0; i < 30; ++i) {
        r.session->engine().setPosition(i * 40);
        r.ui.requestFrame();
        const NoAllocScope guard;
        r.frame();
        most = std::max(most, guard.count());
    }
    CHECK(most <= bitlody::testing::allocations(32));
}
