// A large song must not make the piano roll slow.
#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/Patience.h"
#include "support/NoAlloc.h"

#include "Rig.h"

#include "core/Edit.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// 100 tracks, 2,000 clips and 50,000 notes. The clip on show, on the first track, is as long as the song and has 2,000 of them.
struct Large {
    Project song = Project::createEmpty();
    ClipId longest;
    std::size_t clips = 0, notes = 0;
};

Large largeSong() {
    Large out;
    Project& p = out.song;
    const edit::RoleOf role = [](const Device& d) { return d.type == "chip" ? edit::DeviceRole::instrument : edit::DeviceRole::audioEffect; };
    for (int i = 0; i < 100; ++i) {
        const TrackId id = *edit::addTrack(p, edit::NewTrack{});
        Device d;
        d.type = d.name = "chip";
        REQUIRE(edit::addDevice(p, id, std::move(d), role));
        Track* track = p.editTrack(id);
        const int clips = i == 0 ? 1 : i <= 19 ? 21 : 20;
        for (int c = 0; c < clips; ++c) {
            Clip clip;
            clip.id = p.makeId<ClipId>();
            clip.type = ClipType::midi;
            clip.name = "Clip";
            clip.start = c * 4 * kBar;
            clip.length = i == 0 ? 80 * kBar : 4 * kBar;
            const int count = i == 0 ? 2000 : 24;
            for (int n = 0; n < count; ++n) {
                Note note;
                note.id = p.makeId<NoteId>();
                note.start = clip.length * n / count;
                note.length = i == 0 ? 140 : 600;
                note.pitch = static_cast<std::uint8_t>(48 + (n * 7 + i * 5) % 36);
                note.velocity = static_cast<std::uint8_t>(40 + n % 80);
                clip.midi.edit().notes.push_back(note);
            }
            out.notes += static_cast<std::size_t>(count);
            ++out.clips;
            if (i == 0) out.longest = clip.id;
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

#ifdef NDEBUG
const double kBudget = 1.5 * bitlody::testing::slowness();                  // milliseconds
#else
const double kBudget = 15.0 * bitlody::testing::slowness();                 // without optimisation, for finding what has become much slower
#endif

}  // namespace

TEST_CASE("a frame with a large song stays within its budget", "[speed]") {
    Rig r(1400, 520);
    const Large large = largeSong();
    r.doc().load(large.song);
    REQUIRE(r.song().tracks.size() == 100);
    REQUIRE(large.clips >= 1980);
    REQUIRE(large.notes >= 49000);
    r.editor().ghostNotes = true;
    r.show(large.longest);

    double tick = 0.0;
    const Timing still = timeOf(r, 120, [](int) {});
    const Timing scrolling = timeOf(r, 120, [&](int i) { r.roll().time.scrollTo(700.0 * i, false); });
    r.roll().time.scrollTo(0.0, false);
    r.frame();
    r.select({});
    r.press(r.at(r.notes()[4].start + 60.0, r.notes()[4].pitch));
    const Timing dragging = timeOf(r, 120, [&](int i) {
        const auto p = r.at(static_cast<double>(4 + i % 9) * kStep, 66 + i % 5);
        r.input.drag(p.x, p.y);
    });
    r.release();
    r.roll().showAll(false);
    const Timing everything = timeOf(r, 120, [](int) {});
    r.key("ctrl+a");
    const Timing selected = timeOf(r, 60, [](int) {});
    r.roll().fit(false);
    r.session->engine().playFrom(0);
    const Timing playing = timeOf(r, 90, [&](int) {
        tick = r.session->engine().transport().tick;
        r.session->engine().pump(256);
    });
    r.session->engine().stop();
    std::cout << "piano roll with 100 tracks, " << large.clips << " clips, " << large.notes << " notes, best/median in ms: still " << still.best << "/" << still.median << ", scrolling " << scrolling.best << "/" << scrolling.median << ", dragging " << dragging.best << "/"
              << dragging.median << ", all 80 bars " << everything.best << "/" << everything.median << ", all selected " << selected.best << "/" << selected.median << ", playing " << playing.best << "/" << playing.median << "\n";
    CHECK(tick > 0.0);
    CHECK(still.best < kBudget);
    CHECK(scrolling.best < kBudget);
    CHECK(dragging.best < kBudget);
    CHECK(everything.best < kBudget);
    CHECK(selected.best < kBudget);
    CHECK(playing.best < kBudget);
}

TEST_CASE("the reaction to a change of a large song is quick", "[speed]") {
    Rig r(1400, 520);
    const Large large = largeSong();
    r.doc().load(large.song);
    r.show(large.longest);
    const NoteId note = r.notes()[3].id;
    double without = 0.0;
    int n = 0;
    const auto change = [&] {
        REQUIRE(r.doc().edit(EditInfo("Move", Actor::user(), "drag"), [&](Project& p) {
            return edit::editNotes(p, large.longest, [&](MidiContent& m) -> Result<void> {
                for (auto& one : m.notes)
                    if (one.id == note) one.velocity = static_cast<std::uint8_t>(20 + ++n % 90);
                return {};
            });
        }).ok());
    };
    const double with = milliseconds(change);
    r.panel.reset();
    without = milliseconds(change);
    std::cout << "change of a note: " << without << " ms, with the piano roll " << with << " ms\n";
    CHECK(with - without < 2.0 * kBudget);
}

TEST_CASE("the joint view with three voices and the other tracks visible stays within budget", "[speed]") {
    Rig r(1400, 520);
    const Large large = largeSong();
    r.doc().load(large.song);
    r.editor().ghostNotes = true;
    r.editor().clip = large.longest;
    r.editor().clips = {large.longest, r.song().tracks[1]->clips[0]->id, r.song().tracks[2]->clips[0]->id};
    r.editor().notify();
    r.settle();
    REQUIRE(r.roll().participants().size() == 3);
    const Timing all = timeOf(r, 120, [](int) {});
    std::cout << "joint piano roll, all 80 bars, best/median in ms: " << all.best << "/" << all.median << "\n";
    CHECK(all.best < kBudget);
}

TEST_CASE("what a frame allocates does not depend on the notes", "[speed]") {
    Rig r(1400, 520);
    // The most in one of several frames in which only the playhead moves.
    const auto most = [&] {
        r.input.move(-10.0f, -10.0f);                        // no pointer: the line that explains what is below it is text made anew
        r.run(0.5);
        int count = 0;
        for (int i = 0; i < 30; ++i) {
            r.session->engine().setPosition(i * 40);
            r.ui.requestFrame();
            const NoAllocScope guard;
            r.frame();
            count = std::max(count, guard.count());
        }
        return count;
    };
    r.open({{0, kStep, 60}});
    const int little = most();                               // the canvas makes its stacks and the icons are looked up by name
    const Large large = largeSong();
    r.doc().load(large.song);
    r.editor().ghostNotes = true;
    r.show(large.longest);
    CHECK(most() <= little);
    CHECK(little < bitlody::testing::allocations(40));
}
